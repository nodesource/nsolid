#include "zmq/src/zmq_agent.h"

// Use gtest assertions after parsing the internal agent headers.
#undef ASSERT_EQ
#undef ASSERT_GE
#undef ASSERT_GT
#undef ASSERT_LE
#undef ASSERT_LT
#undef ASSERT_NE
#include "node_test_fixture.h"

namespace node {
namespace nsolid {

class ZmqProfileRegistrationTestPeer : public EnvironmentTestFixture {
 protected:
  void CheckPendingProfiles() {
    const v8::HandleScope handle_scope(isolate_);
    Argv argv;
    Env env{handle_scope, argv};
    const bool was_running = ZmqAgent::is_running.load();
    auto restore_running =
        OnScopeLeave([&] { ZmqAgent::is_running = was_running; });
    ZmqAgent agent;
    agent.metrics_period_ = 1000;
    agent.data_handle_.reset(new ZmqDataHandle(agent));
    ASSERT_EQ(0, agent.data_handle_->config({{"data", "tcp://127.0.0.1:1"}}));
    agent.status_ = ZmqAgent::Buffering;
    ASSERT_EQ(0,
              agent.start_profiling_msg_.init(
                  agent.loop(), +[](nsuv::ns_async*) {}));
    agent.profile_collector_ = std::make_shared<ProfileCollector>(
        agent.loop(), +[](ProfileCollector::ProfileQStor&&) {});
    auto cleanup = OnScopeLeave([&] {
      agent.profile_collector_.reset();
      agent.start_profiling_msg_.close();
      agent.data_handle_.reset();
      uv_run(agent.loop(), UV_RUN_DEFAULT);
    });

    constexpr uint64_t thread_id = UINT64_MAX;
    const nlohmann::json message = {{"args",
                                     {{"threadId", thread_id},
                                      {"duration", uint64_t{100}},
                                      {"trackAllocations", false}}}};
    using Start = int (ZmqAgent::*)(const nlohmann::json&);
    const Start js_starts[] = {&ZmqAgent::start_profiling_from_js,
                               &ZmqAgent::start_heap_profiling_from_js,
                               &ZmqAgent::start_heap_sampling_from_js,
                               &ZmqAgent::start_heap_snapshot_from_js};
    using ConsoleStart =
        int (ZmqAgent::*)(const nlohmann::json&, const std::string&);
    const ConsoleStart console_starts[] = {&ZmqAgent::start_profiling,
                                           &ZmqAgent::start_heap_profiling,
                                           &ZmqAgent::start_heap_sampling,
                                           &ZmqAgent::start_heap_snapshot};
    ProfileOptions options[] = {CPUProfileOptions(),
                                HeapProfileOptions(),
                                HeapSamplingOptions(),
                                HeapSnapshotOptions()};
    for (int i = 0; i < kNumberOfProfileTypes; ++i) {
      auto type = static_cast<ProfileType>(i);
      auto& state = agent.profile_state_[type];
      std::visit([&](auto& opt) { opt.thread_id = thread_id; }, options[i]);
      while (!agent.data_ring_buffer_.empty()) agent.data_ring_buffer_.pop();
      for (int status : {0, static_cast<int>(UV_EPERM)}) {
        // A terminal result can precede its queued start notification.
        state.pending_profiles_map.emplace(
            thread_id, ZmqAgent::ProfileStor{"starting", 0, options[i]});
        agent.do_got_prof(type, thread_id, status, "");
        EXPECT_TRUE(state.pending_profiles_map.empty());
        EXPECT_EQ(state.nr_profiles.load(), 0u);
        ProfileOptions late_options = options[i];
        agent.do_start_prof_end(0, "starting", type, std::move(late_options));
        EXPECT_TRUE(state.pending_profiles_map.empty());
        EXPECT_EQ(state.nr_profiles.load(), 0u);
        ASSERT_FALSE(agent.data_ring_buffer_.empty());
        auto response = nlohmann::json::parse(agent.data_ring_buffer_.front());
        EXPECT_EQ(response["requestId"], "starting");
        EXPECT_EQ(response["command"], ProfileTypeStr[type]);
        agent.data_ring_buffer_.pop();
        if (status < 0 || type != kHeapSnapshot) {
          ASSERT_FALSE(agent.data_ring_buffer_.empty());
          response = nlohmann::json::parse(agent.data_ring_buffer_.front());
          EXPECT_EQ(response["requestId"], "starting");
          EXPECT_EQ(
              response["command"],
              status < 0 ? ProfileTypeStr[type] : ProfileTypeStopStr[type]);
          EXPECT_EQ(response.contains("error"), status < 0);
          agent.data_ring_buffer_.pop();
        }
        EXPECT_TRUE(agent.data_ring_buffer_.empty());
      }

      // Rejected exit notifications must never contribute to the exit wait.
      state.pending_profiles_map.emplace(
          thread_id, ZmqAgent::ProfileStor{"rejected", 0, options[i]});
      agent.exiting_ = true;
      ProfileOptions rejected_options = options[i];
      EXPECT_EQ(UV_ENOTCONN,
                agent.do_start_prof_end(
                    0, "rejected", type, std::move(rejected_options)));
      EXPECT_EQ(state.nr_profiles.load(), 0u);
      agent.do_got_prof(type, thread_id, 0, "");
      EXPECT_TRUE(state.pending_profiles_map.empty());
      EXPECT_EQ(state.nr_profiles.load(), 0u);
      agent.exiting_ = false;

      // The core has finished, but the agent has not consumed the final chunk.
      state.pending_profiles_map.emplace(
          thread_id, ZmqAgent::ProfileStor{"first", 0, options[i]});
      agent.do_got_prof(type, thread_id, 0, "chunk");
      EXPECT_TRUE(state.pending_profiles_map.at(thread_id).acknowledged);
      EXPECT_EQ(state.nr_profiles.load(), 0u);
      ProfileOptions accepted_options = options[i];
      agent.do_start_prof_end(0, "first", type, std::move(accepted_options));
      EXPECT_EQ(state.nr_profiles.load(), type == kHeapSnapshot ? 0u : 1u);
      EXPECT_EQ(UV_EEXIST, (agent.*js_starts[i])(message));
      EXPECT_EQ(UV_EEXIST, (agent.*console_starts[i])(message, "console"));
      ZmqAgent::start_profiling_msg_cb(nullptr, &agent);
      EXPECT_EQ(state.pending_profiles_map.at(thread_id).req_id, "first");
      EXPECT_EQ(state.nr_profiles.load(), type == kHeapSnapshot ? 0u : 1u);

      agent.do_got_prof(type, thread_id, 0, "");
      EXPECT_TRUE(state.pending_profiles_map.empty());
      EXPECT_EQ(state.nr_profiles.load(), 0u);
      // A failed native start must release its reservation and count nothing.
      EXPECT_LT(agent.do_start_prof_init(message, "failed", type, options[i]),
                0);
      EXPECT_TRUE(state.pending_profiles_map.empty());
      EXPECT_EQ(state.nr_profiles.load(), 0u);
    }

    // Exercise successful core startup before rejecting its queued
    // notification.
    const uint64_t live_thread_id = (*env)->thread_id();
    const nlohmann::json live_message = {
        {"args",
         {{"threadId", live_thread_id}, {"duration", uint64_t{10000}}}}};
    ASSERT_EQ(0, agent.start_profiling_from_js(live_message));
    auto& state = agent.profile_state_[kCpu];
    ASSERT_EQ(state.pending_profiles_map.count(live_thread_id), 1u);
    EXPECT_FALSE(state.pending_profiles_map.at(live_thread_id).counted);
    EXPECT_EQ(state.nr_profiles.load(), 0u);
    agent.exiting_ = true;
    ZmqAgent::start_profiling_msg_cb(nullptr, &agent);
    EXPECT_EQ(state.nr_profiles.load(), 0u);
    agent.do_got_prof(kCpu, live_thread_id, 0, "");
    EXPECT_TRUE(state.pending_profiles_map.empty());
    EXPECT_EQ(state.nr_profiles.load(), 0u);
  }
};

TEST_F(ZmqProfileRegistrationTestPeer, RejectOverlappingJsAndConsoleStarts) {
  CheckPendingProfiles();
}

}  // namespace nsolid
}  // namespace node
