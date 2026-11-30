#ifndef SRC_NSOLID_NSOLID_TRACE_H_
#define SRC_NSOLID_NSOLID_TRACE_H_

#if defined(NODE_WANT_INTERNALS) && NODE_WANT_INTERNALS

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lru_map.h"
#include "nsolid.h"
#include "thread_safe.h"

namespace node {
namespace nsolid {
// Predefinitions
class EnvInst;

namespace tracing {

#define NSOLID_SPAN_DNS_TYPES(V)                                               \
  V(kDnsLookup)                                                                \
  V(kDnsLookupService)                                                         \
  V(kDnsResolve)                                                               \
  V(kDnsReverse)

// Each sampled span is sent from JS as a start record and an end record. A
// record is a list of numbers plus one string holding all of its strings,
// each referenced by its length in UTF-16 code units, in order:
//
//   start: kSpanRecordStart, span id high, low, trace id words [4], parent span
//          id high, low, start, monotonic start (NaN if none), type, kind
//   end:   kSpanRecordEnd, span id high, low, end, end reason, status code
//
// followed by any number of entries, each a tag and its fields:
//
//   kSpanRecordName, kSpanRecordStatusMsg, kSpanRecordTraceId,
//   kSpanRecordParentId, kSpanRecordEvent, kSpanRecordLink: string
//   kSpanRecordBuiltinNumber: attribute type, number
//   kSpanRecordBuiltinString: attribute type, string
//   kSpanRecordBool, kSpanRecordNumber: key, number
//   kSpanRecordString, kSpanRecordJson: key, string
//   kSpanRecordDelete: key
//
// Events, links and kSpanRecordJson values are JSON text built by JS. Custom
// attributes set to null are sent as kSpanRecordDelete.
#define NSOLID_SPAN_RECORD_TAGS(V)                                             \
  V(kSpanRecordStart)                                                          \
  V(kSpanRecordEnd)                                                            \
  V(kSpanRecordName)                                                           \
  V(kSpanRecordStatusMsg)                                                      \
  V(kSpanRecordTraceId)                                                        \
  V(kSpanRecordParentId)                                                       \
  V(kSpanRecordBuiltinNumber)                                                  \
  V(kSpanRecordBuiltinString)                                                  \
  V(kSpanRecordBool)                                                           \
  V(kSpanRecordNumber)                                                         \
  V(kSpanRecordString)                                                         \
  V(kSpanRecordJson)                                                           \
  V(kSpanRecordDelete)                                                         \
  V(kSpanRecordEvent)                                                          \
  V(kSpanRecordLink)

#define NSOLID_SPAN_BASE_ATTRS_STRINGS(V)                                      \
  V(kSpanThreadName, std::string, thread_name, thread.name)

#define NSOLID_SPAN_BASE_ATTRS_NUMBERS(V)                                      \
  V(kSpanThreadId, uint64_t, thread_id, thread.id)

#define NSOLID_SPAN_BASE_ATTRS(V)                                              \
  NSOLID_SPAN_BASE_ATTRS_STRINGS(V)                                            \
  NSOLID_SPAN_BASE_ATTRS_NUMBERS(V)

#define NSOLID_SPAN_DNS_ATTRS_STRINGS(V)                                       \
  V(kSpanDnsHostname, std::string, hostname, dns.hostname)                     \
  V(kSpanDnsRRType, std::string, rr_type, dns.rrtype)

#define NSOLID_SPAN_DNS_ATTRS_JSON_STRINGS(V)                                  \
  V(kSpanDnsAddress, std::string, address, dns.address)

#define NSOLID_SPAN_DNS_ATTRS_NUMBERS(V)                                       \
  V(kSpanDnsOpType, Span::DnsOpType, op_type, dns.op_type)                     \
  V(kSpanDnsPort, uint64_t, port, dns.port)

#define NSOLID_SPAN_DNS_ATTRS(V)                                               \
  NSOLID_SPAN_DNS_ATTRS_STRINGS(V)                                             \
  NSOLID_SPAN_DNS_ATTRS_JSON_STRINGS(V)                                        \
  NSOLID_SPAN_DNS_ATTRS_NUMBERS(V)

#define NSOLID_SPAN_HTTP_ATTRS_STRINGS(V)                                      \
  V(kSpanHttpMethod, std::string, method, http.method)                         \
  V(kSpanHttpProtocolVersion, std::string, version, network.protocol.version)  \
  V(kSpanHttpReqUrl, std::string, req_url, http.url)                           \
  V(kSpanHttpStatusMessage, std::string, status_text, http.status_text)

#define NSOLID_SPAN_HTTP_ATTRS_NUMBERS(V)                                      \
  V(kSpanHttpStatusCode, uint64_t, status_code, http.status_code)

#define NSOLID_SPAN_HTTP_ATTRS(V)                                              \
  NSOLID_SPAN_HTTP_ATTRS_STRINGS(V)                                            \
  NSOLID_SPAN_HTTP_ATTRS_NUMBERS(V)

#define NSOLID_SPAN_ATTRS(V)                                                   \
  NSOLID_SPAN_BASE_ATTRS(V)                                                    \
  NSOLID_SPAN_DNS_ATTRS(V)                                                     \
  NSOLID_SPAN_HTTP_ATTRS(V)

#define NSOLID_SPAN_ATTRS_STRINGS(V)                                           \
  NSOLID_SPAN_BASE_ATTRS_STRINGS(V)                                            \
  NSOLID_SPAN_DNS_ATTRS_STRINGS(V)                                             \
  NSOLID_SPAN_HTTP_ATTRS_STRINGS(V)

#define NSOLID_SPAN_ATTRS_NUMBERS(V)                                           \
  NSOLID_SPAN_BASE_ATTRS_NUMBERS(V)                                            \
  NSOLID_SPAN_DNS_ATTRS_NUMBERS(V)                                             \
  NSOLID_SPAN_HTTP_ATTRS_NUMBERS(V)

class SpanRecordReader;

// A start or end record as copied from JS. The strings are kept as Latin-1 or
// as UTF-16 code units, as V8 stored them, and converted to UTF-8 on the
// N|Solid thread.
struct SpanRecord {
  std::vector<double> nums;
  std::string latin1;
  std::u16string utf16;
  // The JS thread's name when the span starts. Start records only.
  std::string thread_name;
};

class Span {
 public:
  enum RecordTag {
#define V(Enum)                                                                \
    Enum,
    NSOLID_SPAN_RECORD_TAGS(V)
#undef V
  };

  enum AttrType {
#define V(Enum, Type, CName, JSName)                                           \
    Enum,
    NSOLID_SPAN_ATTRS(V)
#undef V
  };

  enum DnsOpType {
#define V(Type)                                                                \
    Type,
  NSOLID_SPAN_DNS_TYPES(V)
#undef V
  };

  static const char* traceTypeToString(const Tracer::SpanType& type);

 private:
  explicit Span(uint64_t thread_id);

  // Both return false if the record is malformed. The span is then dropped.
  bool apply_start(SpanRecordReader* reader,
                   uint64_t span_id,
                   const std::string& thread_name);
  bool apply_end(SpanRecordReader* reader);
  bool apply_entries(SpanRecordReader* reader);
  bool add_builtin(uint32_t type, double value);
  bool add_builtin(uint32_t type, const std::string& value);
  // Wall-clock end from the monotonic start, for spans ended by N|Solid.
  void end();
  void finish_attrs();

  Tracer::SpanType type() const;

  friend class TracerImpl;
  Tracer::SpanStor stor_;
  // Unset for explicit epoch starts; forced ends use wall time.
  std::optional<double> start_monotonic_;
};

struct SpanItem {
  uint64_t span_id = 0;
  uint64_t thread_id = -1;
  SpanRecord record;
};


class NODE_EXTERN TracerImpl {
 public:
  TracerImpl();
  ~TracerImpl() = default;

  struct TraceHookStor {
    uint32_t flags;
    Tracer* tracer;
    Tracer::tracer_proxy_sig cb;
    nsolid::internal::user_data data;
  };

  TSList<TracerImpl::TraceHookStor>::iterator addHook(
      uint32_t flags,
      Tracer* tracer,
      void* data,
      Tracer::tracer_proxy_sig cb,
      internal::deleter_sig deleter);

  void addSpanItem(const SpanItem& item);

  // Reports the spans still open on thread_id, or on every thread, as ended
  // at exit.
  void endPendingSpans(uint64_t thread_id, bool all_threads);

  void pushSpanData(SpanItem&& item);

  void removeHook(TSList<TraceHookStor>::iterator it);

  uint32_t traceFlags() { return ts_trace_flags_.load(); }

 private:
  static void end_pending_spans_(TracerImpl* tracer,
                                 uint64_t thread_id,
                                 bool all_threads);
  static void expired_span_cb_(Span trace, TracerImpl* tracer);
  static void get_trace_item_cb_(std::queue<SpanItem>&& q);

  void update_flags();

  LRUMap<uint64_t, Span> pending_spans_;
  TSList<TraceHookStor> trace_hook_list_;
  std::atomic<uint32_t> ts_trace_flags_ = { 0 };
};

}  // namespace tracing
}  // namespace nsolid
}  // namespace node

#endif  // defined(NODE_WANT_INTERNALS) && NODE_WANT_INTERNALS

#endif  // SRC_NSOLID_NSOLID_TRACE_H_
