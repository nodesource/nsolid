#include "../../../deps/nsuv/include/nsuv-inl.h"

#include <node.h>
#include <v8.h>
#include <nsolid.h>

#include <assert.h>
#include <atomic>

using node::nsolid::CpuProfiler;

using v8::FunctionCallbackInfo;
using v8::String;
using v8::Value;

nsuv::ns_mutex profiles_lock;
static uv_sem_t callbacks_ready;
static uv_sem_t callbacks_release;
static uv_sem_t enumeration_ready;
static std::atomic<bool> check_registry_lock{false};
static std::atomic<unsigned> completed_profiles{0};
std::string last_profile = { "" };  // NOLINT


static void profiler_cb(int status, std::string json, uint64_t thread_id) {
  assert(status == 0);

  if (check_registry_lock.exchange(false)) {
    uv_sem_post(&callbacks_ready);
    uv_sem_wait(&enumeration_ready);
    assert(node::nsolid::GetEnvInst(thread_id));
  }

  nsuv::ns_mutex::scoped_lock lock(profiles_lock);
  last_profile += json;
  if (json.empty()) ++completed_profiles;
}


static void StartCpuProfiler(const FunctionCallbackInfo<Value>& args) {
  assert(args[0]->IsNumber());
  assert(args[1]->IsNumber());

  uint64_t thread_id = args[0].As<v8::Uint32>()->Value();
  uint64_t duration = args[1].As<v8::Uint32>()->Value();

  int er = CpuProfiler::TakeProfile(
      node::nsolid::GetEnvInst(thread_id), duration, profiler_cb, thread_id);
  args.GetReturnValue().Set(er);
}


static void StopCpuProfiler(const FunctionCallbackInfo<Value>& args) {
  assert(args[0]->IsNumber());

  uint64_t thread_id = args[0].As<v8::Uint32>()->Value();

  int er = CpuProfiler::StopProfile(node::nsolid::GetEnvInst(thread_id));

  args.GetReturnValue().Set(er);
}

static std::atomic<bool> check_lock_order{false};
static uv_thread_t start_thread;

static void HoldCallbacks(const FunctionCallbackInfo<Value>&) {
  int er = uv_sem_init(&callbacks_ready, 0);
  assert(er == 0);
  er = uv_sem_init(&callbacks_release, 0);
  assert(er == 0);
  er = node::nsolid::QueueCallback([]() {
    uv_sem_post(&callbacks_ready);
    uv_sem_wait(&callbacks_release);
  });
  assert(er == 0);
  uv_sem_wait(&callbacks_ready);
}

static void ReleaseCallbacks(const FunctionCallbackInfo<Value>&) {
  uv_sem_post(&callbacks_release);
}

static void ReleaseAndCheckRegistry(const FunctionCallbackInfo<Value>&) {
  int er = uv_sem_init(&enumeration_ready, 0);
  assert(er == 0);
  check_registry_lock = true;
  uv_thread_t enumerator;
  er = uv_thread_create(
      &enumerator,
      [](void*) {
        uv_sem_wait(&callbacks_ready);
        node::nsolid::GetAllEnvInst([](node::nsolid::SharedEnvInst envinst) {
          if (node::nsolid::GetThreadId(envinst) != 0) return;
          // A profile callback can query the registry while enumeration waits.
          uv_sem_post(&enumeration_ready);
          int er = CpuProfiler::StopProfile(envinst);
          assert(er == UV_ENOENT);
        });
      },
      nullptr);
  assert(er == 0);
  uv_sem_post(&callbacks_release);
  er = uv_thread_join(&enumerator);
  assert(er == 0);
  uv_sem_destroy(&enumeration_ready);
}

static void WaitForCallbacks(const FunctionCallbackInfo<Value>& args) {
  uv_sem_t done;
  int er = uv_sem_init(&done, 0);
  assert(er == 0);
  auto cb = [&done]() { uv_sem_post(&done); };
  if (args[0]->IsTrue()) {
    er = node::nsolid::QueueCallback(uint64_t{20}, cb);
  } else {
    er = node::nsolid::QueueCallback(cb);
  }
  assert(er == 0);
  uv_sem_wait(&done);
  uv_sem_destroy(&done);
}

static node::nsolid::SharedEnvInst retired_env;
static std::atomic<int> removal_start{0};

static void WatchRemoval(const FunctionCallbackInfo<Value>&) {
  int er =
      node::nsolid::ThreadRemovedHook([](node::nsolid::SharedEnvInst envinst) {
        if (node::nsolid::GetThreadId(envinst) == 0) return;
        retired_env = envinst;
        removal_start =
            CpuProfiler::TakeProfile(envinst, 10000, profiler_cb, 0);
        assert(CpuProfiler::StopProfile(envinst) == UV_EBADF);
      });
  assert(er == 0);
}

static void CheckRemoval(const FunctionCallbackInfo<Value>& args) {
  assert(removal_start == UV_EBADF);
  assert(retired_env);
  args.GetReturnValue().Set(CpuProfiler::StopProfile(retired_env));
  retired_env.reset();
}

static void StopTwice(const FunctionCallbackInfo<Value>& args) {
  auto envinst = node::nsolid::GetLocalEnvInst(args.GetIsolate());
  int er = CpuProfiler::StopProfile(envinst);
  assert(er == 0);
  er = CpuProfiler::StopProfile(envinst);
  assert(er == 0);
}

static void StopSync(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(CpuProfiler::StopProfileSync(
      node::nsolid::GetLocalEnvInst(args.GetIsolate())));
}

static void StartAndStopSync(const FunctionCallbackInfo<Value>& args) {
  auto envinst = node::nsolid::GetLocalEnvInst(args.GetIsolate());
  uint64_t duration = args[0].As<v8::Uint32>()->Value();
  int er = CpuProfiler::TakeProfile(envinst, duration, profiler_cb, 0);
  assert(er == 0);
  er = CpuProfiler::StopProfileSync(envinst);
  assert(er == 0);
}

static void StartExitProfile(const FunctionCallbackInfo<Value>& args) {
  auto envinst = node::nsolid::GetLocalEnvInst(args.GetIsolate());
  auto env =
      node::GetCurrentEnvironment(args.GetIsolate()->GetCurrentContext());
  int er = CpuProfiler::TakeProfile(
      envinst,
      uint64_t{0},
      [env, stopped = false](int status, std::string json) mutable {
        if (!stopped) {
          stopped = true;
          int er = node::Stop(env);
          assert(er == 0);
        }
        profiler_cb(status, json, 0);
      });
  assert(er == 0);
}

static void CheckLockOrder(const FunctionCallbackInfo<Value>&) {
  int er = uv_sem_init(&callbacks_ready, 0);
  assert(er == 0);
  check_lock_order = true;
  er = node::nsolid::ThreadAddedHook([](node::nsolid::SharedEnvInst env) {
    if (!check_lock_order.exchange(false)) return;
    // ThreadAddedHook holds the environment scope lock while invoking us.
    auto target = env;
    int er = uv_thread_create(
        &start_thread,
        [](void* data) {
          auto envinst = *static_cast<node::nsolid::SharedEnvInst*>(data);
          uv_sem_post(&callbacks_ready);
          int er = CpuProfiler::TakeProfile(envinst, 10000, profiler_cb, 0);
          assert(er == 0);
        },
        &target);
    assert(er == 0);
    uv_sem_wait(&callbacks_ready);
    // Give the other thread a chance to enter TakeProfile while we hold Scope.
    for (unsigned i = 0; i < 100; ++i) {
      uv_sleep(1);
      er = CpuProfiler::StopProfile(env);
      assert(er == UV_ENOENT);
    }
  });
  assert(er == 0);
  er = uv_thread_join(&start_thread);
  assert(er == 0);
}

static void GetCompletedProfiles(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(completed_profiles.load());
}

static void GetLastProfile(const FunctionCallbackInfo<Value>& args) {
  std::string p;

  {
    nsuv::ns_mutex::scoped_lock lock(profiles_lock);
    p = last_profile;
    last_profile = "";
  }

  args.GetReturnValue().Set(String::NewFromUtf8(
        args.GetIsolate(),
        p.c_str(),
        v8::NewStringType::kNormal).ToLocalChecked());
}


NODE_MODULE_INIT(/* exports, module, context */) {
  NODE_SET_METHOD(exports, "startCpuProfiler", StartCpuProfiler);
  NODE_SET_METHOD(exports, "stopCpuProfiler", StopCpuProfiler);
  NODE_SET_METHOD(exports, "getLastProfile", GetLastProfile);
  NODE_SET_METHOD(exports, "holdCallbacks", HoldCallbacks);
  NODE_SET_METHOD(exports, "releaseCallbacks", ReleaseCallbacks);
  NODE_SET_METHOD(exports, "stopTwice", StopTwice);
  NODE_SET_METHOD(exports, "stopSync", StopSync);
  NODE_SET_METHOD(exports, "startAndStopSync", StartAndStopSync);
  NODE_SET_METHOD(exports, "checkLockOrder", CheckLockOrder);
  NODE_SET_METHOD(exports, "getCompletedProfiles", GetCompletedProfiles);
  NODE_SET_METHOD(exports, "waitForCallbacks", WaitForCallbacks);
  NODE_SET_METHOD(exports, "watchRemoval", WatchRemoval);
  NODE_SET_METHOD(exports, "checkRemoval", CheckRemoval);
  NODE_SET_METHOD(exports, "releaseAndCheckRegistry", ReleaseAndCheckRegistry);
  NODE_SET_METHOD(exports, "startExitProfile", StartExitProfile);

  uint64_t thread_id = node::nsolid::GetThreadId(
      node::nsolid::GetLocalEnvInst(context));
  assert(UINT64_MAX != thread_id);
  if (thread_id == 0) {
    int er = profiles_lock.init(true);
    assert(er == 0);
  }
}
