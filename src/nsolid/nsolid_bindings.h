#ifndef SRC_NSOLID_NSOLID_BINDINGS_H_
#define SRC_NSOLID_NSOLID_BINDINGS_H_

#if defined(NODE_WANT_INTERNALS) && NODE_WANT_INTERNALS

#include <array>
#include <cstdint>

#include "node_snapshotable.h"
#include "v8-fast-api-calls.h"

namespace node {
namespace nsolid {

namespace tracing {
struct SpanRecord;
}  // namespace tracing

class BindingData : public SnapshotableObject {
 public:
  BindingData(Realm* realm, v8::Local<v8::Object> object);

  using InternalFieldInfo = InternalFieldInfoBase;

  SERIALIZABLE_OBJECT_METHODS()
  SET_BINDING_ID(nsolid_binding_data)

  SET_NO_MEMORY_INFO()
  SET_SELF_SIZE(BindingData)
  SET_MEMORY_INFO_NAME(BindingData)

  static void SlowPushClientBucket(
      const v8::FunctionCallbackInfo<v8::Value>& args);
  static void FastPushClientBucket(v8::Local<v8::Object> receiver,
                                   double val,
                                   uint32_t method,
                                   uint32_t status_code,
                                   const v8::FastOneByteString& server_address,
                                   uint32_t server_port,
                                   uint32_t protocol_version);
  static void PushClientBucketImpl(BindingData* data,
                                   double val,
                                   uint32_t method,
                                   uint32_t status_code,
                                   const std::string& server_address,
                                   uint32_t server_port,
                                   uint32_t protocol_version,
                                   const std::string& error_type);

  static void FastPushDnsBucket(v8::Local<v8::Object> receiver,
                                double val,
                                const v8::FastOneByteString& name,
                                const v8::FastOneByteString& error);
  static void SlowPushDnsBucket(
      const v8::FunctionCallbackInfo<v8::Value>& args);

  static void SlowPushServerBucket(
      const v8::FunctionCallbackInfo<v8::Value>& args);
  static void FastPushServerBucket(v8::Local<v8::Object> receiver,
                                   double val,
                                   uint32_t method,
                                   uint32_t status_code,
                                   uint32_t url_scheme,
                                   uint32_t protocol_version,
                                   const v8::FastOneByteString& route);
  static void PushServerBucketImpl(BindingData* data,
                                   double val,
                                   uint32_t method,
                                   uint32_t status_code,
                                   uint32_t url_scheme,
                                   uint32_t protocol_version,
                                   const std::string& route,
                                   const std::string& error_type);

  // nums is an off-heap Float64Array holding count numbers of a span record,
  // and strings all of its strings joined. See NSOLID_SPAN_RECORD_TAGS.
  static void SlowPushSpanRecord(
      const v8::FunctionCallbackInfo<v8::Value>& args);
  static void FastPushSpanRecord(v8::Local<v8::Object> receiver,
                                 v8::Local<v8::Value> nums,
                                 uint32_t count,
                                 const v8::FastOneByteString& strings);
  static void PushSpanRecordImpl(BindingData* data,
                                 tracing::SpanRecord&& record);

  // Fast API versions for GetSpanId and GetTraceId
  static void SlowGetSpanId(const v8::FunctionCallbackInfo<v8::Value>& args);
  static void SlowGetTraceId(const v8::FunctionCallbackInfo<v8::Value>& args);
  static void FastGetSpanId(v8::Local<v8::Object> receiver,
                            v8::Local<v8::Value> buffer);
  static void FastGetTraceId(v8::Local<v8::Object> receiver,
                             v8::Local<v8::Value> buffer);

  static void SlowGetWallTime(const v8::FunctionCallbackInfo<v8::Value>& args);
  static double FastGetWallTime(v8::Local<v8::Value> receiver);

  static void Initialize(v8::Local<v8::Object> target,
                         v8::Local<v8::Value> unused,
                         v8::Local<v8::Context> context,
                         void* priv);
  static void RegisterExternalReferences(
      ExternalReferenceRegistry* registry);

 private:
  // Owned by this realm; regenerated lazily after snapshot deserialization.
  std::array<uint64_t, 2> tracing_id_state_ = {};

  static v8::CFunction fast_push_client_bucket_;
  static v8::CFunction fast_push_dns_bucket_;
  static v8::CFunction fast_push_server_bucket_;
  static v8::CFunction fast_push_span_record_;
  static v8::CFunction fast_get_span_id_;
  static v8::CFunction fast_get_trace_id_;
  static v8::CFunction fast_get_wall_time_;
};

}  // namespace nsolid
}  // namespace node

#endif  // defined(NODE_WANT_INTERNALS) && NODE_WANT_INTERNALS

#endif  // SRC_NSOLID_NSOLID_BINDINGS_H_
