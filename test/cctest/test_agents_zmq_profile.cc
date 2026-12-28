#include "zmq/src/zmq_agent.h"

// NOLINTNEXTLINE(build/c++11)
#include <thread>

#include "gtest/gtest.h"
#include "node_test_fixture.h"

namespace node {
namespace nsolid {

class ZmqProfileTest : public EnvironmentTestFixture {
 protected:
  void CheckFailedProfile(bool with_heap = false) {
    bool was_running = ZmqAgent::is_running;
    auto restore =
        OnScopeLeave([was_running] { ZmqAgent::is_running = was_running; });
    ZmqAgent agent;
    agent.metrics_period_ = 1000;
    CPUProfileOptions options{};
    options.thread_id = 0;
    auto& state = agent.profile_state_[kCpu];
    state.pending_profiles_map.emplace(
        options.thread_id,
        ZmqAgent::ProfileStor{"failed-profile", 0, options, true, true});
    state.nr_profiles = 1;
    state.last_main_profile = "failed-profile";
    if (with_heap) {
      HeapSamplingOptions heap_options{};
      heap_options.thread_id = options.thread_id;
      auto& heap = agent.profile_state_[kHeapSampl];
      heap.pending_profiles_map.emplace(
          options.thread_id,
          ZmqAgent::ProfileStor{"heap-profile", 0, heap_options, true, true});
      heap.nr_profiles = 1;
    }
    agent.exiting_ = true;
    agent.profile_on_exit_ = true;

    uv_sem_t waiting;
    ASSERT_EQ(0, uv_sem_init(&waiting, 0));
    int result = UV_ETIMEDOUT;
    std::thread waiter([&] {
      uv_mutex_lock(&agent.stop_lock_);
      EXPECT_TRUE(agent.pending_profiles());
      uv_sem_post(&waiting);
      // Match stop(true), but bound the wait if the error loses its wakeup.
      do {
        result = uv_cond_timedwait(
            &agent.stop_cond_, &agent.stop_lock_, 10 * uint64_t{1000000000});
      } while (result == 0 && agent.pending_profiles());
      uv_mutex_unlock(&agent.stop_lock_);
    });
    uv_sem_wait(&waiting);
    agent.do_got_prof(kCpu, options.thread_id, UV_ENOENT, "");
    EXPECT_TRUE(state.last_main_profile.empty());
    if (with_heap) {
      EXPECT_TRUE(agent.pending_profiles());
      // There is no data channel, so the final stop message fails to send.
      agent.do_got_prof(kHeapSampl, options.thread_id, 0, "");
    }
    waiter.join();
    uv_sem_destroy(&waiting);

    EXPECT_EQ(0, result);
    EXPECT_FALSE(agent.pending_profiles());
    EXPECT_TRUE(state.pending_profiles_map.empty());
    EXPECT_EQ(0u, state.nr_profiles.load());
    EXPECT_TRUE(agent.profile_state_[kHeapSampl].pending_profiles_map.empty());
    EXPECT_EQ(0u, agent.profile_state_[kHeapSampl].nr_profiles.load());
  }
};

TEST_F(ZmqProfileTest, TerminalErrorReleasesReservationAndWakesExit) {
  CheckFailedProfile();
}

TEST_F(ZmqProfileTest, TerminalErrorThenStopSendFailureWakesExit) {
  CheckFailedProfile(true);
}

}  // namespace nsolid
}  // namespace node
