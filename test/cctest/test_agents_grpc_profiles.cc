#include "grpc/src/grpc_agent.h"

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
namespace grpc {

class GrpcAgentTest : public NodeZeroIsolateTestFixture {
 protected:
  void CheckFailedUpload(int status) {
    GrpcAgent agent;
    CPUProfileOptions options{};
    options.thread_id = 42;
    auto& state = agent.profile_state_[kCpu];
    state.pending_profiles_map.emplace(
        42,
        GrpcAgent::ProfileStor{"failed-upload", nullptr, options, false, true});
    state.nr_profiles = 1;

    // OnDone ran before the final native result and cleared the stream.
    agent.got_profile({0, "{\"nodes\":", kCpu, options});
    EXPECT_EQ(1u, state.nr_profiles);
    EXPECT_EQ(1u, state.pending_profiles_map.size());
    agent.got_profile({status, "", kCpu, options});
    EXPECT_EQ(0u, state.nr_profiles);
    EXPECT_TRUE(state.pending_profiles_map.empty());
    EXPECT_FALSE(agent.pending_profiles());
  }

  void CheckDroppedContinuousProfiles() {
    GrpcAgent agent;
    CPUProfileOptions options{};
    options.thread_id = 42;
    ProfileCollector::ProfileQStor result{0, "{\"nodes\":", kCpu, options};

    const int statuses[] = {0, UV_ECANCELED};
    for (int status : statuses) {
      agent.nsolid_service_stub_.reset();
      result.status = 0;
      result.profile = "{\"nodes\":";
      agent.got_continuous_profile(result);
      ASSERT_EQ(1u, agent.cont_profile_stor_map_.size());
      EXPECT_EQ(nullptr, agent.cont_profile_stor_map_.at(42).stream);

      // Reconnect between chunks: the tail must not open an upload stream.
      agent.nsolid_service_stub_ =
          grpcagent::NSolidService::NewStub(::grpc::CreateChannel(
              "127.0.0.1:1", ::grpc::InsecureChannelCredentials()));
      result.profile = "[]}";
      agent.got_continuous_profile(result);
      ASSERT_EQ(1u, agent.cont_profile_stor_map_.size());
      EXPECT_EQ(nullptr, agent.cont_profile_stor_map_.at(42).stream);

      result.status = status;
      result.profile.clear();
      agent.got_continuous_profile(result);
      EXPECT_TRUE(agent.cont_profile_stor_map_.empty());
    }
  }
};

TEST_F(GrpcAgentTest, DropContinuousProfileUntilTerminalResult) {
  CheckDroppedContinuousProfiles();
}

TEST_F(GrpcAgentTest, FailedUploadBeforeFinalChunk) {
  CheckFailedUpload(0);
}

TEST_F(GrpcAgentTest, FailedUploadBeforeProfileError) {
  CheckFailedUpload(UV_ECANCELED);
}

}  // namespace grpc
}  // namespace nsolid
}  // namespace node
