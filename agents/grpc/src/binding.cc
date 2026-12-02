#include "node_internals.h"
#include "node_external_reference.h"
#include "grpc_agent.h"
#include "util.h"
#include "nsolid/nsolid_util.h"
#include "asserts-cpp/asserts.h"


using v8::Context;
using v8::FunctionCallbackInfo;
using v8::Isolate;
using v8::Local;
using v8::Number;
using v8::Object;
using v8::Uint32;
using v8::Value;

namespace node {
namespace nsolid {
namespace grpc {

static void Snapshot(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  uint64_t thread_id = ThreadId(context);

  grpcagent::CommandRequest req;
  req.set_command("snapshot");
  req.set_requestid(utils::generate_unique_id());
  auto* command_args = req.mutable_args();
  auto* snapshot_args = command_args->mutable_profile();
  snapshot_args->set_thread_id(thread_id);
  auto* metadata = snapshot_args->mutable_metadata();
  auto* fields = metadata->mutable_fields();
  (*fields)["reason"].set_string_value("Agent API");
  SharedGrpcAgent agent = GrpcAgent::Inst();
  args.GetReturnValue().Set(
      agent != nullptr ? agent->start_heap_snapshot_from_js(req)
                       : fill_error_stor(ErrorType::ENotAvailable).code);
}

static void StartCPUProfile(const FunctionCallbackInfo<Value>& args) {
  ASSERT_EQ(1, args.Length());
  ASSERT(args[0]->IsNumber());
  Isolate* isolate = args.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  uint64_t thread_id = ThreadId(context);
  uint64_t timeout = args[0].As<Number>()->Value();

  grpcagent::CommandRequest req;
  req.set_command("profile");
  req.set_requestid(utils::generate_unique_id());
  auto* command_args = req.mutable_args();
  auto* profile_args = command_args->mutable_profile();
  profile_args->set_thread_id(thread_id);
  profile_args->set_duration(timeout);
  auto* metadata = profile_args->mutable_metadata();
  auto* fields = metadata->mutable_fields();
  (*fields)["reason"].set_string_value("Agent API");
  SharedGrpcAgent agent = GrpcAgent::Inst();
  args.GetReturnValue().Set(
      agent != nullptr ? agent->start_cpu_profile_from_js(req)
                       : fill_error_stor(ErrorType::ENotAvailable).code);
}

static void EndCPUProfile(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(
    CpuProfiler::StopProfileSync(GetLocalEnvInst(args.GetIsolate())));
}

static void StartHeapProfile(const FunctionCallbackInfo<Value>& args) {
  ASSERT_EQ(2 , args.Length());
  ASSERT(args[0]->IsNumber());
  ASSERT(args[1]->IsBoolean());
  Isolate* isolate = args.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  uint64_t thread_id = ThreadId(context);
  uint64_t timeout = args[0].As<Number>()->Value();
  bool track_allocations = args[1]->BooleanValue(isolate);

  grpcagent::CommandRequest req;
  req.set_command("heap_profile");
  req.set_requestid(utils::generate_unique_id());
  auto* command_args = req.mutable_args();
  auto* profile_args = command_args->mutable_profile();
  profile_args->set_thread_id(thread_id);
  profile_args->set_duration(timeout);
  auto* metadata = profile_args->mutable_metadata();
  auto* fields = metadata->mutable_fields();
  (*fields)["reason"].set_string_value("Agent API");
  auto* heap_profile = profile_args->mutable_heap_profile();
  heap_profile->set_track_allocations(track_allocations);
  SharedGrpcAgent agent = GrpcAgent::Inst();
  args.GetReturnValue().Set(
      agent != nullptr ? agent->start_heap_profile_from_js(req)
                       : fill_error_stor(ErrorType::ENotAvailable).code);
}

static void EndHeapProfile(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(
    Snapshot::StopTrackingHeapObjectsSync(GetLocalEnvInst(args.GetIsolate())));
}

static void StartHeapSampling(const FunctionCallbackInfo<Value>& args) {
  ASSERT_EQ(4, args.Length());
  ASSERT(args[0]->IsNumber());
  ASSERT(args[1]->IsUint32());
  ASSERT(args[2]->IsUint32());
  ASSERT(args[3]->IsNumber());
  Isolate* isolate = args.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  uint64_t thread_id = ThreadId(context);
  uint64_t sample_interval = args[0].As<Number>()->Value();
  uint32_t stack_depth = args[1].As<Uint32>()->Value();
  uint32_t flags = args[2].As<Uint32>()->Value();
  uint64_t duration = args[3].As<Number>()->Value();

  grpcagent::CommandRequest req;
  req.set_command("heap_sampling");
  req.set_requestid(utils::generate_unique_id());
  auto* command_args = req.mutable_args();
  auto* profile_args = command_args->mutable_profile();
  profile_args->set_thread_id(thread_id);
  profile_args->set_duration(duration);
  auto* metadata = profile_args->mutable_metadata();
  auto* fields = metadata->mutable_fields();
  (*fields)["reason"].set_string_value("Agent API");
  auto* heap_sampling = profile_args->mutable_heap_sampling();
  heap_sampling->set_sample_interval(sample_interval);
  heap_sampling->set_stack_depth(stack_depth);
  heap_sampling->set_flags(flags);
  SharedGrpcAgent agent = GrpcAgent::Inst();
  args.GetReturnValue().Set(
      agent != nullptr ? agent->start_heap_sampling_from_js(req)
                       : fill_error_stor(ErrorType::ENotAvailable).code);
}

static void EndHeapSampling(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(
    Snapshot::StopSamplingSync(GetLocalEnvInst(args.GetIsolate())));
}

static void Start(const FunctionCallbackInfo<Value>& args) {
  SharedGrpcAgent agent = GrpcAgent::Inst();
  args.GetReturnValue().Set(agent != nullptr ? agent->start() : UV_ECANCELED);
}

static void StopForTesting(const FunctionCallbackInfo<Value>& args) {
  SharedGrpcAgent agent = GrpcAgent::Inst();
  args.GetReturnValue().Set(agent != nullptr ? agent->stop() : UV_ECANCELED);
}

static void DisableBackoffForTesting(const FunctionCallbackInfo<Value>& args) {
  GrpcAgent::DisableBackoffForTesting();
}

static void ArmProfileStartSignalForTesting(
    const FunctionCallbackInfo<Value>& args) {
  SharedGrpcAgent agent = GrpcAgent::Inst();
  ASSERT_NOT_NULL(agent.get());
  agent->ArmProfileStartSignalForTesting();
}

static void RegisterExternalReferences(ExternalReferenceRegistry* registry) {
  registry->Register(Snapshot);
  registry->Register(StartCPUProfile);
  registry->Register(EndCPUProfile);
  registry->Register(StartHeapProfile);
  registry->Register(EndHeapProfile);
  registry->Register(StartHeapSampling);
  registry->Register(EndHeapSampling);
  registry->Register(Start);
  registry->Register(StopForTesting);
  registry->Register(DisableBackoffForTesting);
  registry->Register(ArmProfileStartSignalForTesting);
}

void InitGrpcAgent(Local<Object> exports,
                  Local<Value> unused,
                  Local<Context> context,
                  void* priv) {
  NODE_SET_METHOD(exports, "snapshot", Snapshot);
  NODE_SET_METHOD(exports, "profile", StartCPUProfile);
  NODE_SET_METHOD(exports, "profileEnd", EndCPUProfile);
  NODE_SET_METHOD(exports, "heapProfile", StartHeapProfile);
  NODE_SET_METHOD(exports, "heapProfileEnd", EndHeapProfile);
  NODE_SET_METHOD(exports, "heapSampling", StartHeapSampling);
  NODE_SET_METHOD(exports, "heapSamplingEnd", EndHeapSampling);
  if (!node::nsolid::IsMainThread(node::nsolid::GetLocalEnvInst(context))) {
    return;
  }

  NODE_SET_METHOD(exports, "start", Start);
  NODE_SET_METHOD(exports, "stopForTesting", StopForTesting);
  NODE_SET_METHOD(
      exports, "disableBackoffForTesting", DisableBackoffForTesting);
  NODE_SET_METHOD(exports,
                  "armProfileStartSignalForTesting",
                  ArmProfileStartSignalForTesting);
}

}  // namespace grpc
}  // namespace nsolid
}  // namespace node

NODE_BINDING_CONTEXT_AWARE_INTERNAL(nsolid_grpc_agent,
                                    node::nsolid::grpc::InitGrpcAgent)
NODE_BINDING_EXTERNAL_REFERENCE(nsolid_grpc_agent,
                                node::nsolid::grpc::RegisterExternalReferences)
