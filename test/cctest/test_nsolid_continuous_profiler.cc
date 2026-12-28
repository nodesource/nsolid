#include "nsolid/continuous_profiler.h"
#include "nsolid/nsolid_cpu_profiler.h"

#include <limits>
#include <memory>
// NOLINTNEXTLINE(build/c++11)
#include <thread>

#include "gtest/gtest.h"
#include "node_test_fixture.h"

namespace node {
namespace nsolid {

class ContinuousProfilerTest : public EnvironmentTestFixture {
 protected:
  void SetUp() override {
    EnvironmentTestFixture::SetUp();
    ASSERT_EQ(0, uv_loop_init(&loop_));
    profiler_ = std::make_shared<ContinuousProfiler>(&loop_);
    profiler_->Initialize();
    // Force a failed start without requiring a running V8 isolate. The prepare
    // handle retries this thread until profiling is disabled or hooks are gone.
    nsuv::ns_mutex::scoped_lock lock(profiler_->thread_mutex_);
    profiler_->thread_ids_.insert(std::numeric_limits<uint64_t>::max());
  }

  void TearDown() override {
    if (profiler_ != nullptr) {
      profiler_->Close();
      profiler_.reset();
      EXPECT_EQ(0, uv_run(&loop_, UV_RUN_DEFAULT));
      EXPECT_EQ(0, uv_loop_close(&loop_));
    }
    EnvironmentTestFixture::TearDown();
  }

  bool IsRetrying() {
    return uv_is_active(profiler_->prepare_->base_handle()) != 0;
  }

  size_t PendingThreads() {
    nsuv::ns_mutex::scoped_lock lock(profiler_->thread_mutex_);
    return profiler_->pending_threads_.size();
  }

  uint64_t Interval() { return profiler_->interval_; }

  void QueuePendingThread(uint64_t thread_id) {
    nsuv::ns_mutex::scoped_lock lock(profiler_->thread_mutex_);
    profiler_->thread_ids_.clear();
    profiler_->thread_ids_.insert(thread_id);
    profiler_->pending_threads_.insert(thread_id);
  }

  bool IsProfiling(uint64_t thread_id) {
    nsuv::ns_mutex::scoped_lock lock(profiler_->thread_mutex_);
    return profiler_->currently_profiling_threads_.count(thread_id) != 0;
  }

  uint64_t RegisterHook() {
    return profiler_->RegisterHook([](const ProfileCollector::ProfileQStor&) {
      FAIL() << "The nonexistent thread must not deliver a profile";
    });
  }

  void DiscardCpuProfile(SharedEnvInst envinst) {
    EnvInst::Scope scope(envinst);
    auto cpu_profiler = NSolidCpuProfiler::Inst();
    nsuv::ns_mutex::scoped_lock lock(cpu_profiler->blocked_cpu_profilers_);
    auto it = cpu_profiler->cpu_profiler_map_.find(GetThreadId(envinst));
    ASSERT_NE(it, cpu_profiler->cpu_profiler_map_.end());
    auto& stor = it->second;
    ASSERT_NE(nullptr, stor.profiler_);
    auto title =
        v8::String::NewFromUtf8(isolate_, stor.title_.c_str()).ToLocalChecked();
    // Make V8 return no profile when the normal stop path next runs.
    auto profile = stor.profiler_->StopProfiling(title);
    ASSERT_NE(nullptr, profile);
    profile->Delete();
  }

  void CheckFailedCpuProfile(bool synchronous) {
    const v8::HandleScope handle_scope(isolate_);
    Argv argv;
    Env env{handle_scope, argv};
    auto envinst = GetLocalEnvInst(isolate_);
    uint64_t thread_id = GetThreadId(envinst);
    QueuePendingThread(thread_id);
    unsigned errors = 0;
    unsigned completions = 0;
    ASSERT_NE(0u,
              profiler_->RegisterHook(
                  [&](const ProfileCollector::ProfileQStor& data) {
                    if (data.status != 0) {
                      EXPECT_EQ(UV_ENOENT, data.status);
                      EXPECT_TRUE(data.profile.empty());
                      ++errors;
                    } else if (data.profile.empty()) {
                      ++completions;
                    }
                  }));
    auto run_interrupts = [&] {
      v8::Script::Compile(env.context(), v8::String::Empty(isolate_))
          .ToLocalChecked()
          ->Run(env.context())
          .ToLocalChecked();
    };
    profiler_->Enable(60000);
    uv_run(&loop_, UV_RUN_NOWAIT);
    ASSERT_TRUE(IsProfiling(thread_id));
    run_interrupts();
    DiscardCpuProfile(envinst);
    ASSERT_FALSE(HasFatalFailure());
    profiler_->Disable();

    if (synchronous) {
      EXPECT_EQ(UV_ENOENT, CpuProfiler::StopProfileSync(envinst));
    } else {
      EXPECT_EQ(0, CpuProfiler::StopProfile(envinst));
      run_interrupts();
      uv_sem_t serialized;
      ASSERT_EQ(0, uv_sem_init(&serialized, 0));
      ASSERT_EQ(0, QueueCallback([&] { uv_sem_post(&serialized); }));
      uv_sem_wait(&serialized);
      uv_sem_destroy(&serialized);
    }
    uv_run(&loop_, UV_RUN_NOWAIT);
    EXPECT_EQ(1u, errors);
    EXPECT_EQ(0u, completions);
    EXPECT_FALSE(IsProfiling(thread_id));

    // A terminal error must release the thread so a later capture can start.
    run_interrupts();
    profiler_->Enable(60000);
    uv_run(&loop_, UV_RUN_NOWAIT);
    EXPECT_TRUE(IsProfiling(thread_id));
    run_interrupts();
    profiler_->Disable();
    EXPECT_EQ(0, CpuProfiler::StopProfileSync(envinst));
    uv_run(&loop_, UV_RUN_NOWAIT);
    EXPECT_EQ(1u, errors);
    EXPECT_EQ(1u, completions);
    EXPECT_FALSE(IsProfiling(thread_id));
  }

  uv_loop_t loop_;
  SharedContinuousProfiler profiler_;
};

TEST_F(ContinuousProfilerTest, ForeignEnableAndLatestConfiguration) {
  ASSERT_NE(0u, RegisterHook());
  std::thread enable([this] { profiler_->Enable(17); });
  enable.join();
  EXPECT_FALSE(IsRetrying());
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_TRUE(IsRetrying());
  EXPECT_EQ(1u, PendingThreads());

  std::thread disable([this] {
    profiler_->Enable(29);
    profiler_->Disable();
  });
  disable.join();
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_FALSE(IsRetrying());
  EXPECT_EQ(0u, PendingThreads());
  EXPECT_EQ(29u, Interval());

  std::thread reenable([this] { profiler_->Enable(0); });
  reenable.join();
  EXPECT_FALSE(IsRetrying());
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_TRUE(IsRetrying());
  EXPECT_EQ(kDefaultContCpuProfileIntervalMs, Interval());
}

TEST_F(ContinuousProfilerTest, ForeignHookChanges) {
  profiler_->Enable();
  uint64_t hook = 0;
  std::thread registration([this, &hook] { hook = RegisterHook(); });
  registration.join();
  ASSERT_NE(0u, hook);
  EXPECT_FALSE(IsRetrying());
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_TRUE(IsRetrying());

  std::thread removal(
      [this, hook] { EXPECT_TRUE(profiler_->UnregisterHook(hook)); });
  removal.join();
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_FALSE(IsRetrying());
  EXPECT_EQ(0u, PendingThreads());

  std::thread stale([this] {
    uint64_t hook = RegisterHook();
    EXPECT_TRUE(profiler_->UnregisterHook(hook));
  });
  stale.join();
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_FALSE(IsRetrying());
  EXPECT_EQ(0u, PendingThreads());
}

TEST_F(ContinuousProfilerTest, SuccessfulUpdateClearsPendingThread) {
  const v8::HandleScope handle_scope(isolate_);
  Argv argv;
  Env env{handle_scope, argv};
  auto envinst = GetLocalEnvInst(isolate_);
  uint64_t thread_id = GetThreadId(envinst);
  QueuePendingThread(thread_id);
  ASSERT_NE(
      0u,
      profiler_->RegisterHook([](const ProfileCollector::ProfileQStor&) {}));
  profiler_->Enable(60000);
  uv_run(&loop_, UV_RUN_NOWAIT);
  EXPECT_TRUE(IsProfiling(thread_id));
  EXPECT_EQ(0u, PendingThreads());
  EXPECT_FALSE(IsRetrying());

  profiler_->Disable();
  // Force the queued V8 interrupt even when the isolate loop is unreferenced.
  v8::Script::Compile(env.context(), v8::String::Empty(isolate_))
      .ToLocalChecked()
      ->Run(env.context())
      .ToLocalChecked();
  EXPECT_EQ(0, NSolidCpuProfiler::Inst()->StopProfilingSync(envinst));
}

TEST_F(ContinuousProfilerTest, CloseWithPendingUpdateAndForeignOwner) {
  uint64_t hook = RegisterHook();
  uv_sem_t queued;
  uv_sem_t closed;
  ASSERT_EQ(0, uv_sem_init(&queued, 0));
  ASSERT_EQ(0, uv_sem_init(&closed, 0));
  std::thread producer([profiler = profiler_, hook, &queued, &closed] {
    profiler->Enable(17);
    uv_sem_post(&queued);
    uv_sem_wait(&closed);
    profiler->Enable(29);
    profiler->Disable();
    EXPECT_TRUE(profiler->UnregisterHook(hook));
    EXPECT_EQ(
        0u,
        profiler->RegisterHook([](const ProfileCollector::ProfileQStor&) {}));
    EXPECT_FALSE(profiler->IsEnabled());
    // Release the last owner on a foreign thread after the loop is gone.
  });
  uv_sem_wait(&queued);
  profiler_->Close();
  profiler_->Close();
  profiler_.reset();
  EXPECT_EQ(0, uv_run(&loop_, UV_RUN_DEFAULT));
  EXPECT_EQ(0, uv_loop_close(&loop_));
  uv_sem_post(&closed);
  producer.join();
  uv_sem_destroy(&queued);
  uv_sem_destroy(&closed);
}

TEST_F(ContinuousProfilerTest, MissingCpuProfileSyncIsTerminal) {
  CheckFailedCpuProfile(true);
}

TEST_F(ContinuousProfilerTest, MissingCpuProfileAsyncIsTerminal) {
  CheckFailedCpuProfile(false);
}

}  // namespace nsolid
}  // namespace node
