#include <algorithm>
#include <cmath>

#include "env-inl.h"
#include "node_internals.h"
#include "nsolid_api.h"
#include "nsolid_trace.h"
#include "nsolid_util.h"
#include "simdutf.h"

#define NANOS_PER_SEC 1000000000

namespace node {
namespace nsolid {
namespace tracing {

constexpr uint64_t span_item_q_interval = 100;
constexpr size_t span_item_q_max_size = 100;

// Most significant nibble first, matching the JS encoding of the same words.
static void AppendHex32(std::string* out, uint32_t val) {
  static constexpr char kHex[] = "0123456789abcdef";
  for (int shift = 28; shift >= 0; shift -= 4) {
    out->push_back(kHex[(val >> shift) & 0xf]);
  }
}

static std::string Hex64(uint64_t val) {
  std::string out;
  out.reserve(16);
  AppendHex32(&out, static_cast<uint32_t>(val >> 32));
  AppendHex32(&out, static_cast<uint32_t>(val));
  return out;
}

/*static*/
const char* Span::traceTypeToString(const Tracer::SpanType& type) {
  switch (type) {
#define V(Enum, Val, Str)                                                      \
    case Tracer::Enum:                                                     \
      return #Str;
  NSOLID_SPAN_TYPES(V)
#undef V
  }

  return nullptr;
}


Span::Span(uint64_t thread_id) {
  stor_.parent_id = "0000000000000000";
  stor_.start = 0;
  stor_.end = 0;
  stor_.kind = Tracer::kInternal;
  stor_.type = Tracer::kSpanNone;
  stor_.status_code = Tracer::kUnset;
  stor_.end_reason = Tracer::kSpanEndOk;
  stor_.attrs = "{ ";
  stor_.thread_id = thread_id;
}

// Reads the numbers of a SpanRecord in order, and the strings they reference
// in order, converted to UTF-8. Every read fails instead of reading past the
// end, so a malformed record can only be dropped.
class SpanRecordReader {
 public:
  explicit SpanRecordReader(const SpanRecord& record) : record_(record) {}

  bool at_end() const { return pos_ == record_.nums.size(); }

  // Whether every string was read: a record mustn't carry unused text.
  bool strings_done() const { return offset_ == strings_length(); }

  bool number(double* out) {
    if (at_end()) {
      return false;
    }
    *out = record_.nums[pos_++];
    return true;
  }

  bool uint32(uint32_t* out) {
    double val;
    if (!number(&val) || !(val >= 0 && val <= UINT32_MAX) ||
        std::trunc(val) != val) {
      return false;
    }
    *out = static_cast<uint32_t>(val);
    return true;
  }

  bool string(std::string* out) {
    uint32_t length;
    if (!uint32(&length) || length > strings_length() - offset_) {
      return false;
    }
    if (record_.utf16.empty()) {
      const char* data = record_.latin1.data() + offset_;
      out->resize(length * 2);
      out->resize(simdutf::convert_latin1_to_utf8(data, length, out->data()));
    } else {
      // Lone surrogates become U+FFFD, as with node::Utf8Value.
      std::u16string well_formed(length, u'\0');
      simdutf::to_well_formed_utf16(
          record_.utf16.data() + offset_, length, well_formed.data());
      out->resize(simdutf::utf8_length_from_utf16(well_formed.data(), length));
      out->resize(simdutf::convert_utf16_to_utf8(
          well_formed.data(), length, out->data()));
    }
    offset_ += length;
    return true;
  }

 private:
  size_t strings_length() const {
    return record_.utf16.empty() ? record_.latin1.size() : record_.utf16.size();
  }

  const SpanRecord& record_;
  size_t pos_ = 0;
  size_t offset_ = 0;
};

// Integers come out as JSON integers, as in the JSON text JS used to send:
// nlohmann::json parses them as signed or unsigned, everything else as double.
static void AppendJsonNumber(std::string* out, double val) {
  if (std::trunc(val) == val && val >= -9223372036854775808.0 &&
      val < 18446744073709551616.0) {
    *out += val < 0 ? std::to_string(static_cast<int64_t>(val))
                    : std::to_string(static_cast<uint64_t>(val));
  } else {
    *out += json(val).dump();
  }
}

static void AppendJsonString(std::string* out, const std::string& val) {
  *out += json(val).dump(-1, ' ', false, json::error_handler_t::replace);
}

static bool IsSpanType(uint32_t type) {
  switch (type) {
#define V(Enum, Val, Str) case Tracer::Enum:
    NSOLID_SPAN_TYPES(V)
#undef V
    return type != Tracer::kSpanNone;
  }
  return false;
}

bool Span::apply_start(SpanRecordReader* reader,
                       uint64_t span_id,
                       const std::string& thread_name) {
  std::array<uint32_t, 4> trace_id;
  uint32_t parent_high;
  uint32_t parent_low;
  double start;
  double monotonic;
  uint32_t type;
  uint32_t kind;
  if (!reader->uint32(&trace_id[0]) || !reader->uint32(&trace_id[1]) ||
      !reader->uint32(&trace_id[2]) || !reader->uint32(&trace_id[3]) ||
      !reader->uint32(&parent_high) || !reader->uint32(&parent_low) ||
      !reader->number(&start) || !reader->number(&monotonic) ||
      !reader->uint32(&type) || !reader->uint32(&kind) ||
      !std::isfinite(start) || !IsSpanType(type) || kind > Tracer::kConsumer) {
    return false;
  }

  stor_.start = start;
  if (std::isfinite(monotonic)) {
    start_monotonic_ = monotonic;
  }
  stor_.type = static_cast<Tracer::SpanType>(type);
  stor_.kind = static_cast<Tracer::SpanKind>(kind);
  stor_.span_id = Hex64(span_id);
  stor_.trace_id.clear();
  stor_.trace_id.reserve(32);
  for (uint32_t word : trace_id) {
    AppendHex32(&stor_.trace_id, word);
  }
  // A zero parent keeps the default all-zeros parent_id.
  const uint64_t parent_id = (uint64_t{parent_high} << 32) | parent_low;
  if (parent_id != 0) {
    stor_.parent_id = Hex64(parent_id);
  }
  if (!thread_name.empty()) {
    add_builtin(kSpanThreadName, thread_name);
  }

  return apply_entries(reader);
}

bool Span::apply_end(SpanRecordReader* reader) {
  double end;
  uint32_t end_reason;
  uint32_t status_code;
  if (!reader->number(&end) || !reader->uint32(&end_reason) ||
      !reader->uint32(&status_code) || !std::isfinite(end) ||
      end_reason > Tracer::kSpanEndExpired || status_code > Tracer::kError) {
    return false;
  }

  stor_.end = end;
  stor_.end_reason = static_cast<Tracer::EndReason>(end_reason);
  stor_.status_code = static_cast<Tracer::SpanStatusCode>(status_code);
  return apply_entries(reader);
}

bool Span::apply_entries(SpanRecordReader* reader) {
  // The record's custom attributes, as one JSON object merged over the
  // built-in ones, like each object JS used to send. JSON values, which can
  // hold escapes the consumers reject, go in objects of their own so they
  // can't take the other attributes with them. Keys are unique in a record.
  std::string extra;
  std::string key;
  std::string str;
  while (!reader->at_end()) {
    uint32_t tag;
    uint32_t type;
    double val;
    if (!reader->uint32(&tag)) {
      return false;
    }

    switch (tag) {
      case kSpanRecordName:
        if (!reader->string(&stor_.name)) return false;
        break;
      case kSpanRecordStatusMsg:
        if (!reader->string(&stor_.status_msg)) return false;
        break;
      case kSpanRecordTraceId:
        if (!reader->string(&stor_.trace_id)) return false;
        break;
      case kSpanRecordParentId:
        if (!reader->string(&stor_.parent_id)) return false;
        break;
      case kSpanRecordEvent:
        if (!reader->string(&str)) return false;
        stor_.events.push_back(std::move(str));
        break;
      case kSpanRecordLink:
        if (!reader->string(&str)) return false;
        stor_.links.push_back(std::move(str));
        break;
      case kSpanRecordBuiltinNumber:
        if (!reader->uint32(&type) || !reader->number(&val) ||
            !add_builtin(type, val)) {
          return false;
        }
        break;
      case kSpanRecordBuiltinString:
        if (!reader->uint32(&type) || !reader->string(&str) ||
            !add_builtin(type, str)) {
          return false;
        }
        break;
      case kSpanRecordJson:
        if (!reader->string(&key) || !reader->string(&str)) return false;
        stor_.extra_attrs.push_back("{");
        AppendJsonString(&stor_.extra_attrs.back(), key);
        stor_.extra_attrs.back() += ':' + str + '}';
        break;
      case kSpanRecordBool:
      case kSpanRecordNumber:
      case kSpanRecordString:
      case kSpanRecordDelete:
        if (!reader->string(&key)) return false;
        AppendJsonString(&extra, key);
        extra += ':';
        if (tag == kSpanRecordDelete) {
          extra += "null";
        } else if (tag == kSpanRecordBool || tag == kSpanRecordNumber) {
          if (!reader->number(&val) || !std::isfinite(val)) return false;
          if (tag == kSpanRecordBool) {
            extra += val != 0 ? "true" : "false";
          } else {
            AppendJsonNumber(&extra, val);
          }
        } else {
          if (!reader->string(&str)) return false;
          AppendJsonString(&extra, str);
        }
        extra += ',';
        break;
      default:
        return false;
    }
  }

  if (!reader->strings_done()) {
    return false;
  }

  if (!extra.empty()) {
    extra.back() = '}';
    stor_.extra_attrs.push_back('{' + extra);
  }

  return true;
}

void Span::end() {
  double end;
  if (start_monotonic_.has_value()) {
    double now = (uv_hrtime() - performance::performance_process_start) / 1e6;
    end = stor_.start + (now - start_monotonic_.value());
  } else {
    end = GetCurrentTimeInMicroseconds() / 1000;
  }
  stor_.end = std::max(stor_.start, end);
}

// Numeric built-in attributes are unsigned integers. Other values are skipped,
// as JS only sends them for its own attributes.
bool Span::add_builtin(uint32_t type, double value) {
  switch (type) {
#define V(Enum, Type, CName, JSName)                                           \
  case Enum:                                                                   \
    if (!(value >= 0 && value < 18446744073709551616.0)) {                     \
      return true;                                                             \
    }                                                                          \
    stor_.attrs += "\"" #JSName "\":";                                         \
    stor_.attrs += std::to_string(static_cast<uint64_t>(value));               \
    break;
    NSOLID_SPAN_ATTRS_NUMBERS(V)
#undef V
    default:
      return false;
  }

  stor_.attrs += ",";
  return true;
}

bool Span::add_builtin(uint32_t type, const std::string& value) {
  switch (type) {
#define V(Enum, Type, CName, JSName)                                           \
  case Enum:                                                                   \
    stor_.attrs += "\"" #JSName "\":";                                         \
    AppendJsonString(&stor_.attrs, value);                                     \
    break;
    NSOLID_SPAN_ATTRS_STRINGS(V)
#undef V
#define V(Enum, Type, CName, JSName)                                           \
  case Enum:                                                                   \
    stor_.attrs += "\"" #JSName "\":";                                         \
    stor_.attrs += value;                                                      \
    break;
    NSOLID_SPAN_DNS_ATTRS_JSON_STRINGS(V)
#undef V
    default:
      return false;
  }

  stor_.attrs += ",";
  return true;
}

// Closes the built-in attributes object before the span is reported.
void Span::finish_attrs() {
  stor_.attrs.pop_back();
  stor_.attrs += "}";
}

Tracer::SpanType Span::type() const {
  return stor_.type;
}

// At most this many spans stay open at once. Past it, the oldest is reported
// as expired: requests that never end mustn't grow memory without bound.
constexpr size_t kMaxPendingSpans = 10000;

TracerImpl::TracerImpl():
    pending_spans_(5UL * 60UL * NANOS_PER_SEC, expired_span_cb_, this) {
  pending_spans_.set_max_size(kMaxPendingSpans);
}

TSList<TracerImpl::TraceHookStor>::iterator TracerImpl::addHook(
    uint32_t flags,
    Tracer* tracer,
    void* data,
    Tracer::tracer_proxy_sig cb,
    internal::deleter_sig deleter) {
  ts_trace_flags_.fetch_or(flags);
  update_flags();
  return trace_hook_list_.push_back(
    { flags, tracer, cb, nsolid::internal::user_data(data, deleter) });
}


void TracerImpl::addSpanItem(const SpanItem& item) {
  SpanRecordReader reader(item.record);
  uint32_t tag;
  uint32_t high;
  uint32_t low;
  if (!reader.uint32(&tag) || !reader.uint32(&high) || !reader.uint32(&low)) {
    return;
  }

  if (tag == Span::kSpanRecordStart) {
    Span span(item.thread_id);
    if (span.apply_start(&reader, item.span_id, item.record.thread_name)) {
      // A span ID already pending keeps its first span.
      pending_spans_.insert(item.span_id, std::move(span));
    }
    return;
  }

  auto it = pending_spans_.find(item.span_id);
  if (tag != Span::kSpanRecordEnd || it == pending_spans_.end()) {
    // A span missing here has already been reported as expired.
    return;
  }

  Span& span = it->second;
  if (span.apply_end(&reader)) {
    span.finish_attrs();
    trace_hook_list_.for_each([&](auto& stor) {
      if (stor.flags & span.type()) {
        stor.cb(stor.tracer, span.stor_, stor.data.get());
      }
    });
  }

  pending_spans_.erase(item.span_id);
  pending_spans_.clean();
}

void TracerImpl::endPendingSpans(uint64_t thread_id, bool all_threads) {
  // Without hooks no span can be pending: a thread exiting costs nothing.
  if (!all_threads && traceFlags() == 0) {
    return;
  }

  int r =
      nsolid::QueueCallback(end_pending_spans_, this, thread_id, all_threads);
  if (r != 0) {
    // Nothing to do here
  }
}

void TracerImpl::end_pending_spans_(TracerImpl* tracer,
                                    uint64_t thread_id,
                                    bool all_threads) {
  // Process the span records still queued first, so a span that has already
  // ended isn't reported as ended at exit, and one that has just started is
  // reported at all. The queue is only started once a hook was added.
  if (tracer->traceFlags() != 0) {
    EnvList::Inst()->span_item_q_.Flush();
  }

  std::vector<uint64_t> ended;
  for (auto& item : tracer->pending_spans_) {
    auto& span = item.second;
    if (!all_threads && span.stor_.thread_id != thread_id) {
      continue;
    }

    span.stor_.end_reason = Tracer::kSpanEndExit;
    span.end();
    span.finish_attrs();
    tracer->trace_hook_list_.for_each([&](auto& stor) {
      if (stor.flags & span.type()) {
        stor.cb(stor.tracer, span.stor_, stor.data.get());
      }
    });
    ended.push_back(item.first);
  }

  if (all_threads) {
    tracer->pending_spans_.clear();
    return;
  }

  for (uint64_t span_id : ended) {
    tracer->pending_spans_.erase(span_id);
  }
}

void TracerImpl::pushSpanData(SpanItem&& item) {
  EnvList::Inst()->send_trace_data(std::move(item));
}


void TracerImpl::removeHook(TSList<TraceHookStor>::iterator it) {
  trace_hook_list_.erase(it);
  // recalculate trace_flags_ after removing the hook
  uint32_t flags = 0;
  trace_hook_list_.for_each([&flags](auto& stor) {
    flags |= stor.flags;
  });

  ts_trace_flags_.store(flags);
  update_flags();
}


// To safely update the trace_flags_ check in which thread we're in. If in
// EnvList thread, update it right away
void TracerImpl::update_flags() {
  uint32_t flags = ts_trace_flags_.load();
  EnvList* envlist = EnvList::Inst();
  envlist->UpdateTracingFlags(flags);

  if (flags) {
    CHECK_EQ(envlist->span_item_q_.Start(span_item_q_interval,
                                         span_item_q_max_size,
                                         get_trace_item_cb_), 0);
  }
}


void TracerImpl::expired_span_cb_(Span span, TracerImpl* tracer) {
  span.stor_.end_reason = Tracer::kSpanEndExpired;
  span.end();
  span.finish_attrs();
  tracer->trace_hook_list_.for_each([&](auto& stor) {
    if (stor.flags & span.type()) {
      stor.cb(stor.tracer, std::move(span.stor_), stor.data.get());
    }
  });
}


void TracerImpl::get_trace_item_cb_(std::queue<tracing::SpanItem>&& q) {
  EnvList* envlist = EnvList::Inst();
  DCHECK(utils::are_threads_equal(uv_thread_self(), envlist->thread()));
  if (q.empty()) {
    return;
  }

  auto tracer = envlist->GetTracer();
  while (!q.empty()) {
    SpanItem&& item = std::move(q.front());
    tracer->addSpanItem(item);
    q.pop();
  }
}

}  // namespace tracing
}  // namespace nsolid
}  // namespace node
