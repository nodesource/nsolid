#include "nsolid_api.h"
#include "nsolid/nsolid_heap_snapshot.h"
#include "nsolid_bindings.h"
#include "node_buffer.h"
#include "nsolid_cpu_profiler.h"
#include "nsolid/continuous_profiler.h"
#include "grpc/src/grpc_agent.h"
#include "otlp/src/otlp_agent.h"
#include "otlp/src/otlp_common.h"
#include "statsd/src/statsd_agent.h"
#include "util.h"
#include "env-inl.h"
#include "uv.h"
#include "node_debug.h"
#include "node_internals.h"
#include "node_external_reference.h"
#include "memory_tracker-inl.h"
#include "node_perf.h"
#include "node_url.h"
#include "simdutf.h"
#include "v8-fast-api-calls.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

#ifdef __POSIX__
#include <unistd.h>  // getpid, _exit
#endif

#if defined(__linux__)
#include <sys/utsname.h>
#endif

#define MICROS_PER_SEC 1000000
#define NANOS_PER_SEC 1000000000

constexpr size_t kHistogramSnapshotQueueLimit = 2;

namespace node {
namespace nsolid {

using nsuv::ns_async;
using nsuv::ns_mutex;
using nsuv::ns_thread;
using nsuv::ns_timer;

using tracing::Span;
using tracing::SpanItem;

using v8::ArrayBuffer;
using v8::BackingStore;
using v8::Context;
using v8::FastOneByteString;
using v8::Float64Array;
using v8::Function;
using v8::FunctionCallbackInfo;
using v8::GCCallbackFlags;
using v8::GCType;
using v8::HandleScope;
using v8::HeapCodeStatistics;
using v8::HeapStatistics;
using v8::Integer;
using v8::Isolate;
using v8::JSON;
using v8::Local;
using v8::Message;
using v8::Name;
using v8::NewStringType;
using v8::Null;
using v8::Number;
using v8::Object;
using v8::StackFrame;
using v8::StackTrace;
using v8::String;
using v8::Symbol;
using v8::Uint32;
using v8::Uint32Array;
using v8::Uint8Array;
using v8::Value;
using v8::WeakCallbackInfo;
using v8::WeakCallbackType;

using opentelemetry::sdk::metrics::Aggregation;
using opentelemetry::sdk::metrics::AttributesHashMap;
using opentelemetry::sdk::metrics::Base2ExponentialHistogramPointData;
using opentelemetry::sdk::metrics::MetricAttributes;
using opentelemetry::sdk::metrics::PointDataAttributes;

static void calculateHttpDnsPtiles(
    std::vector<double>& bucket,  // NOLINT(runtime/references)
    std::atomic<double>& median,  // NOLINT(runtime/references)
    std::atomic<double>& ptile);  // NOLINT(runtime/references)
static void calculatePtiles(std::vector<double>* vals, double* med, double* nn);
static void harvestHistogram(UniqueAttributesHashMap& hashmap,
                             SharedPointDataAttributes& points);

// EnvList runs a timer every blocked_loop_interval milliseconds to check if
// any thread have been blocked longer than the threadshold passed to
// OnBlockedLoopHook().
constexpr uint64_t blocked_loop_interval = 100;
constexpr uint64_t datapoints_q_interval = 100;
constexpr size_t datapoints_q_max_size = 100;

static const char* get_startuptime_name(const char* name);

static std::string OneByteToUtf8(const FastOneByteString& input) {
  std::string out;
  out.resize(input.length * 2);

  const size_t actual_length = simdutf::convert_latin1_to_utf8(
      input.data, input.length, out.data());
  out.resize(actual_length);
  return out;
}


EnvInst::EnvInst(Environment* env)
    : count_fields(),
      gc_fields(),
      tmetrics(env->thread_id()),
      env_(env),
      isolate_(env->isolate()),
      event_loop_(env->event_loop()),
      thread_id_(env->thread_id()),
      creation_thread_(uv_thread_self()),
      is_main_thread_(env->is_main_thread()),
      module_info_(),
      module_info_stringified_(),
      metrics_info_(),
      prev_metrics_cb_time_(uv_hrtime()),
      res_arr_(),
      gc_ring_(1000),
      trace_flags_(EnvList::Inst()->GetTracer()->traceFlags()),
      trace_sample_rate_(EnvList::Inst()->trace_sample_rate()),
      has_metrics_stream_hooks_(
        EnvList::Inst()->metrics_stream_hook_list_.size() > 0) {
  int er;

  er = eloop_cmds_msg_.init(event_loop_, run_event_loop_cmds_, this);
  CHECK_EQ(er, 0);
  er = interrupt_msg_.init(event_loop_, run_interrupt_msg_, this);
  CHECK_EQ(er, 0);
  er = metrics_handle_.init(event_loop_);
  CHECK_EQ(er, 0);
  er = info_lock_.init(true);
  CHECK_EQ(er, 0);
  er = startup_times_lock_.init(true);
  CHECK_EQ(er, 0);
  er = histogram_snapshots_lock_.init(true);
  CHECK_EQ(er, 0);
  er = scope_lock_.init_recursive(true);
  CHECK_EQ(er, 0);
  er = custom_command_stor_map_lock_.init(true);
  CHECK_EQ(er, 0);
  er = source_files_lock_.init(true);
  CHECK_EQ(er, 0);

  eloop_cmds_msg_.unref();
  interrupt_msg_.unref();
  metrics_handle_.unref();
  er = metrics_handle_.start(uv_metrics_cb_, this);
  CHECK_EQ(er, 0);
}


void EnvInst::CloseInstHandles() {
  // Serialize handle closure with scope-protected profile completion.
  EnvInst::Scope scp(this);
  auto close_and_finish = [&](uv_handle_t* handle) {
    env()->CloseHandle(handle, [](uv_handle_t* handle) {
#ifdef DEBUG
      memset(handle, 0xab, uv_handle_size(handle->type));
#endif
    });
  };

  close_and_finish(eloop_cmds_msg_.base_handle());
  close_and_finish(interrupt_msg_.base_handle());
  close_and_finish(metrics_handle_.base_handle());
}


int EnvInst::RunCommand(SharedEnvInst envinst_sp,
                        user_cb_sig cb,
                        void* data,
                        CommandType type) {
  // If the return value is empty then the thread no longer exists.
  if (!envinst_sp) {
    return UV_ESRCH;
  }

  // About to run a command, so lock access to the EnvInst to prevent other
  // Commands from running or the Worker from shutting down.
  EnvInst::Scope scp(envinst_sp);

  // Check if the Environment has already been destroyed even though the
  // EnvInst instance still existed in the map.
  if (!scp.Success()) {
    return UV_EBADF;
  }

  if (type == CommandType::Interrupt) {
    EnvInst::CmdQueueStor cmd_stor = { envinst_sp, cb, data };
    // Send it off to both locations. The first to run will retrieve the data
    // from the queue.
    envinst_sp->interrupt_cb_q_.enqueue(std::move(cmd_stor));
    envinst_sp->isolate()->RequestInterrupt(run_interrupt_, nullptr);
    return envinst_sp->interrupt_msg_.send();
  }

  if (type == CommandType::InterruptOnly) {
    EnvInst::CmdQueueStor cmd_stor = { envinst_sp, cb, data };
    envinst_sp->interrupt_only_cb_q_.enqueue(std::move(cmd_stor));
    envinst_sp->isolate()->RequestInterrupt(run_interrupt_only_, nullptr);
    return 0;
  }

  // Add the command to be executed by the target thread_id. If the thread is
  // already shutting down then the command will not run. But the user will be
  // notified of this by EnvironmentDeletionHook().
  if (type == CommandType::EventLoop) {
    EnvInst::CmdQueueStor cmd_stor = { envinst_sp, cb, data };
    envinst_sp->eloop_cmds_q_.enqueue(std::move(cmd_stor));
    return envinst_sp->eloop_cmds_msg_.send();
  }

  return UV_EINVAL;
}

void EnvInst::PushClientBucket(double value,
                               MetricsStream::HttpDatapointAttrs&& attrs) {
  send_datapoint(MetricsStream::Type::kHttpClient, value, std::move(attrs));
}

void EnvInst::PushServerBucket(double value,
                               MetricsStream::HttpDatapointAttrs&& attrs) {
  send_datapoint(MetricsStream::Type::kHttpServer, value, std::move(attrs));
}

void EnvInst::PushDnsBucket(double value,
                            MetricsStream::DnsDatapointAttrs&& attrs) {
  send_datapoint(MetricsStream::Type::kDns, value, std::move(attrs));
}

std::string EnvInst::GetModuleInfo() {
  ns_mutex::scoped_lock lock(info_lock_);
  if (!module_info_stringified_.empty())
    return module_info_stringified_;
  module_info_stringified_ = "[";
  for (auto item : module_info_) {
    module_info_stringified_ += item.second;
    module_info_stringified_ += ",";
  }
  if (module_info_stringified_.length() > 1)
    module_info_stringified_.pop_back();
  module_info_stringified_ += "]";
  return module_info_stringified_;
}


static void AppendStartupTimeString(const std::string& name,
                                    int64_t tm,
                                    std::string* mstr) {
  uint32_t sec;
  uint32_t ns;

  if (tm <= 0) {
    *mstr += nlohmann::json(name).dump() + ": [0,0],";
    return;
  }

  // In order to replicate the same data that is returned by the JS API
  // process.hrtime() we're using the same transformation as is used in
  // node_process_methods.cc.
  sec = ((tm / NANOS_PER_SEC) >> 32) * 0x100000000 +
        ((tm / NANOS_PER_SEC) & 0xffffffff);
  ns = tm % NANOS_PER_SEC;
  *mstr += nlohmann::json(name).dump() + ":[" + std::to_string(sec) + "," +
           std::to_string(ns) + "],";
}


std::string EnvInst::GetStartupTimesJSON() const {
  std::string mstr = "{";
  {
    ns_mutex::scoped_lock lock(startup_times_lock_);
    for (auto item : startup_times_) {
      AppendStartupTimeString(item.first,
                              item.second - env()->time_origin(),
                              &mstr);
    }
  }
  mstr.pop_back();
  mstr += "}";
  return mstr;
}

std::map<std::string, uint64_t> EnvInst::GetStartupTimes() const {
  ns_mutex::scoped_lock lock(startup_times_lock_);
  return startup_times_;
}


void EnvInst::GetThreadMetrics(ThreadMetrics::MetricsStor* stor) {
  DCHECK(utils::are_threads_equal(uv_thread_self(), creation_thread()));
  CHECK_NE(env(), nullptr);

  stor->current_hrtime_ = uv_hrtime();
  stor->timestamp = utils::ms_since_epoch();
  stor->thread_id = thread_id();
  stor->thread_name = GetThreadName();
  stor->active_handles = event_loop()->active_handles;
  stor->active_requests = event_loop()->active_reqs.count;
  stor->fs_handles_closed = fs_handles_closed_;
  stor->fs_handles_opened = fs_handles_opened_;


  get_event_loop_stats_(this, stor);
  get_heap_stats_(this, stor);
  get_gc_stats_(this, stor);
  get_http_dns_stats_(this, stor);
}

std::vector<HistogramSnapshot> EnvInst::TakeHistogramSnapshots(bool otlp) {
  ns_mutex::scoped_lock lock(histogram_snapshots_lock_);
  auto& pending = otlp ? otlp_histogram_snapshots_ : grpc_histogram_snapshots_;
  std::vector<HistogramSnapshot> snapshots(
      std::make_move_iterator(pending.begin()),
      std::make_move_iterator(pending.end()));
  pending.clear();
  return snapshots;
}

void EnvInst::SetModuleInfo(const char* path, const char* module) {
  ns_mutex::scoped_lock lock(info_lock_);
  module_info_[path] = module;
  module_info_stringified_.clear();
}


void EnvInst::SetStartupTime(const char* name, uint64_t ts) {
  ns_mutex::scoped_lock lock(startup_times_lock_);
  // Don't want to overwrite another startup time, so use insert.
  startup_times_.insert({ name, ts });
}


void EnvInst::SetNodeStartupTime(const char* name, uint64_t ts) {
  ns_mutex::scoped_lock lock(startup_times_lock_);
  startup_times_.insert({ get_startuptime_name(name), ts });
}


std::string EnvInst::GetOnBlockedBody() {
  DCHECK(utils::are_threads_equal(creation_thread(), uv_thread_self()));
  uv_metrics_t metrics;
  SharedEnvInst envinst = GetCurrent(isolate_);
  if (envinst == nullptr) {
    return "";
  }

  HandleScope scope(isolate_);
  Local<StackTrace> stack =
      StackTrace::CurrentStackTrace(isolate_, 100, StackTrace::kDetailed);

  // In this case there was no stack because this was called when the thread
  // was idle (or in some other case where there's no stack available).
  if (stack->GetFrameCount() == 0) {
    return "";
  }

  std::string body_string = "{";
  // TODO(trevnorris): REMOVE provider_times so libuv don't need to use the
  // floating patch.
  uv_metrics_info(envinst->event_loop(), &metrics);
  uint64_t exit_time = metrics.loop_count == 0 ?
    env()->time_origin() : provider_times().second;

  body_string += "\"threadId\":";
  body_string += std::to_string(thread_id_);
  body_string += ",\"blocked_for\":";
  body_string += std::to_string((uv_hrtime() - exit_time) / MICROS_PER_SEC);
  body_string += ",\"loop_id\":";
  body_string += std::to_string(metrics.loop_count);
  body_string += ",\"callback_cntr\":";
  body_string += std::to_string(makecallback_cntr_);

  // Add a space after the [ in case the stack frame count == 0. Then the
  // pop_back() won't make the JSON invalid.
  body_string += ",\"stack\":[ ";

  for (int i = 0; i < stack->GetFrameCount(); i++) {
    std::string frame = "{";
    Local<StackFrame> stack_frame = stack->GetFrame(isolate_, i);
    bool is_eval = stack_frame->IsEval();

    frame += "\"is_eval\":";
    frame += is_eval ? "true" : "false";
    frame += ",\"script_name\":";

    Local<String> script_name_v;
    if (!is_eval || stack_frame->GetScriptId() != Message::kNoScriptIdInfo) {
      script_name_v = stack_frame->GetScriptName();
      // GetScriptName() can return an empty handle so check for it
      if (script_name_v.IsEmpty()) {
        frame += "null";
      } else {
        node::Utf8Value s(isolate_, script_name_v);
        nlohmann::json script_n(*s);
        frame += script_n.dump();
      }
    } else {
      frame += "null";
    }

    Local<String> fn_name_s = stack_frame->GetFunctionName();
    frame += ",\"function_name\":";
    if (!fn_name_s.IsEmpty() && fn_name_s->Length() >= 0) {
      node::Utf8Value f(isolate_, fn_name_s);
      nlohmann::json function_n(*f);
      frame += function_n.dump();
    } else {
      frame += "null";
    }

    frame += ",\"line_number\":";
    frame += std::to_string(stack_frame->GetLineNumber());
    frame += ",\"column\":";
    frame += std::to_string(stack_frame->GetColumn());
    frame += ",\"scriptId\":";
    frame += std::to_string(stack_frame->GetScriptId());

    frame += "},";
    body_string += frame;
  }

  body_string.pop_back();
  body_string += "]}";

  return body_string;
}


std::string EnvInst::GetThreadName() const {
  return thread_name_;
}


void EnvInst::SetThreadName(const std::string& name) {
  thread_name_ = name;
}


SharedEnvInst EnvInst::GetInst(uint64_t thread_id) {
  auto* envlist = EnvList::Inst();
  ns_mutex::scoped_lock lock(envlist->map_lock_);
  auto item = envlist->env_map_.find(thread_id);
  return item != envlist->env_map_.end() ?
    item->second : SharedEnvInst();
}


SharedEnvInst EnvInst::GetCurrent(Isolate* isolate) {
  Environment* env = Environment::GetCurrent(isolate);
  return env == nullptr ? nullptr : env->envinst_;
}


SharedEnvInst EnvInst::GetCurrent(Local<Context> context) {
  Environment* env = Environment::GetCurrent(context);
  return env == nullptr ? nullptr : env->envinst_;
}


EnvInst* EnvInst::GetEnvLocalInst(Isolate* isolate) {
  Environment* env = Environment::GetCurrent(isolate);
  return env == nullptr ? nullptr : env->envinst_.get();
}


SharedEnvInst EnvInst::Create(Environment* env) {
  SharedEnvInst envinst_sp(new EnvInst(env), [](EnvInst* e) { delete e; });
  return envinst_sp;
}


bool EnvInst::can_call_into_js() const {
  return env()->can_call_into_js();
}


const char* get_startuptime_name(const char* name) {
  if (strncmp(name, "environment", sizeof("environment")) == 0)
    return "loaded_environment";
  if (strncmp(name, "nodeStart", sizeof("nodeStart")) == 0)
    return "initialized_node";
  if (strncmp(name, "v8Start", sizeof("v8Start")) == 0)
    return "initialized_v8";
  if (strncmp(name, "loopStart", sizeof("loopStart")) == 0)
    return "loop_start";
  if (strncmp(name, "loopExit", sizeof("loopExit")) == 0)
    return "loop_exit";
  if (strncmp(name, "bootstrapComplete", sizeof("bootstrapComplete")) == 0)
    return "bootstrap_complete";
  return name;
}


// No need to propagate EnvInst as a shared_ptr since it's lifetime is directly
// tied to the lifetime of the handle running these commands.
void EnvInst::run_event_loop_cmds_(ns_async*, EnvInst* envinst) {
  CmdQueueStor stor;
  while (envinst->eloop_cmds_q_.dequeue(stor)) {
    // Make sure the passed envinst is the same as the EnvInst instance
    // retrieved from the queue. If they're not then the event loop command
    // was queued on the wrong EnvInst instance.
    CHECK_EQ(envinst, stor.envinst_sp.get());
    stor.cb(stor.envinst_sp, stor.data);
  }
}


void EnvInst::run_interrupt_msg_(ns_async*, EnvInst* envinst) {
  CmdQueueStor stor;
  // Need to disable access to JS from here, but first need to make sure the
  // Isolate still exists before trying to disable JS access.
  if (envinst->env() != nullptr) {
    Isolate::DisallowJavascriptExecutionScope scope(
        envinst->isolate(),
        Isolate::DisallowJavascriptExecutionScope::CRASH_ON_FAILURE);
    while (envinst->interrupt_cb_q_.dequeue(stor)) {
      stor.cb(stor.envinst_sp, stor.data);
    }
    return;
  }

  while (envinst->interrupt_cb_q_.dequeue(stor)) {
    stor.cb(stor.envinst_sp, stor.data);
  }
}


void EnvInst::run_interrupt_(Isolate* isolate, void*) {
  SharedEnvInst envinst_sp = GetCurrent(isolate);
  if (!envinst_sp) {
    return;
  }

  run_interrupt_msg_(nullptr, envinst_sp.get());
}


void EnvInst::run_interrupt_only_(Isolate* isolate, void*) {
  SharedEnvInst envinst_sp = GetCurrent(isolate);
  CmdQueueStor stor;

  if (!envinst_sp) {
    return;
  }

  while (envinst_sp->interrupt_only_cb_q_.dequeue(stor)) {
    stor.cb(stor.envinst_sp, stor.data);
  }
}


void EnvInst::handle_cleanup_cb_(Environment* env, uv_handle_t* handle, void*) {
  env->CloseHandle(handle, [](uv_handle_t*) { /* do something here? */ });
}


/* Calculate the exponential moving average using the Poisson window function
 * combined with a time constant adjustment so even though the calculation is
 * only done once every loop, the smoothing curve acts as if it was time-series
 * data.
 *
 * The expanded equation for this is:
 *
 *                           /-ΔT \
 *                           |----|
 *                           \ τ  /
 *    s   =  s      + (1 - e       ) * (x  - s     )
 *     t      (t-1)                      t    (t-1)
 *
 * Where:
 *    ΔT - the difference in time since the last calculation in seconds
 *    τ  - the time constant for the calculation in seconds
 *    x  - new value to add to the exponential rolling avg
 */
static double inc_rolling_avg(double avg, double val, double dur, double cor) {
  return avg + (1 - exp(-dur / cor)) * (val - avg);
}


// Update the exponentially weighted moving average.
static void update_avgs(double val, double* arr, double dur) {
  // Track moving average over minimal duration.
  arr[0] = inc_rolling_avg(arr[0], val, dur, 5);
  // Each n passed is calculated for 1 min, 5 min and 15 min.
  arr[1] = inc_rolling_avg(arr[1], val, dur, 60);
  arr[2] = inc_rolling_avg(arr[2], val, dur, 300);
  arr[3] = inc_rolling_avg(arr[3], val, dur, 900);
}


static std::string gen_unblocked_body(uint64_t blocked_for,
                                      uint64_t loop_id,
                                      uint64_t callback_cntr) {
  std::string body_string = "{\"blocked_for\":";
  body_string += std::to_string(blocked_for);
  body_string += ",\"loop_id\":";
  body_string += std::to_string(loop_id);
  body_string += ",\"callback_cntr\":";
  body_string += std::to_string(callback_cntr);
  body_string += "}";
  return body_string;
}


// Called every event loop iteration to update loop specific metrics.
void EnvInst::uv_metrics_cb_(nsuv::ns_prepare* handle, EnvInst* envinst) {
  uv_metrics_t* metrics = envinst->metrics_info();
  uint64_t metrics_cb_time = uv_hrtime();
  uint64_t idle_time = uv_metrics_idle_time(envinst->event_loop());
  uint64_t loop_duration;
  uint64_t loop_idle_time;
  uint64_t loop_proc_time;
  uint64_t events_procd;
  uint64_t events_waiting;
  uint64_t provider_delay;
  uint64_t proc_delay;
  double res_metric;

  DCHECK_EQ(handle, &envinst->metrics_handle_);

  uv_metrics_info(handle->get_loop(), envinst->metrics_info());

  if (metrics->events_waiting - envinst->prev_events_waiting_ > 0)
    envinst->loop_with_events_++;

  // Use the previous values to calculate the values for this loop iteration.
  loop_duration = metrics_cb_time - envinst->prev_metrics_cb_time_;
  loop_idle_time = idle_time - envinst->prev_loop_idle_time_;
  // Clamp loop_idle_time to avoid unsigned underflow in loop_proc_time when
  // clock skew causes idle_time to be slightly larger than loop_duration.
  if (loop_idle_time > loop_duration)
    loop_idle_time = loop_duration;
  loop_proc_time = loop_duration - loop_idle_time;
  events_procd = metrics->events - envinst->prev_events_processed_;
  events_waiting = metrics->events_waiting - envinst->prev_events_waiting_;

  // Calculate aggregate time the waiting events sat in the event queue until
  // being received by the event loop under the assumption that all events were
  // uniformly received in time.
  // This is calculated by multiplying the number of events that were waiting
  // to be processed by the amount of time the previous loop iteration took to
  // execute, then divide by 2.
  // Don't worry about loosing the decimal part of the math. It's measured in
  // nanoseconds, and loosing sub-nanosecond parts has no effect.
  // TODO(trevnorris): if events_waiting == 0 wouldn't that also affect this?
  provider_delay = envinst->prev_loop_proc_time_ * events_waiting / 2;

  // Calculate aggregate time events waited to be processed after being
  // received by the event loop.
  // This is calculatd by multiplying how long the current loop iteration took
  // to complete by one minus the total events that were processed, then
  // divide by 2.
  // Reason for doing one minus the total number of events processed is because
  // the first event had zero wait time before processing began.
  // Don't worry about loosing the decimal part of the math. It's measured in
  // nanoseconds, and loosing sub-nanosecond parts has no effect.
  proc_delay = events_procd == 0 ? 0 : loop_proc_time * (events_procd - 1) / 2;

  // Calculate the responsiveness metric.
  res_metric = loop_proc_time == 0 || events_procd == 0 ? 0 : 1.0 *
    (provider_delay + proc_delay) / loop_proc_time;

  // The correction here is supposed to be increments of 1 sec. But since the
  // loop can happen at any time, change loop_duration as a percentage of 1
  // second.
  update_avgs(res_metric,
              envinst->res_arr_,
              1.0 * loop_duration / NANOS_PER_SEC);

  // Update the estimated lag time by using the provider_delay, but store it in
  // milliseconds.
  envinst->rolling_est_lag_ = inc_rolling_avg(
      envinst->rolling_est_lag_,
      events_waiting == 0 ? 0 : envinst->prev_loop_proc_time_ / 1e6,
      1.0 * loop_duration / NANOS_PER_SEC,
      1);

  // Accumulate and store the total provider and processing delay onto the
  // event loop instance.
  envinst->provider_delay_ += provider_delay;
  envinst->processing_delay_ += proc_delay;
  envinst->prev_loop_proc_time_ = loop_proc_time;
  envinst->prev_metrics_cb_time_ = metrics_cb_time;
  envinst->prev_loop_idle_time_ = idle_time;
  envinst->prev_events_processed_ = metrics->events;
  envinst->prev_events_waiting_ = metrics->events_waiting;

  if (envinst->reported_blocked_) {
    // Only generate the stack and call the unblocked hook callbacks if the
    // body was already generated for OnBlockedLoopHook.
    if (envinst->blocked_body_created_) {
      EnvList::Inst()->unblocked_loop_q_.enqueue({
        EnvInst::GetInst(envinst->thread_id()),
        gen_unblocked_body(std::ceil(1.0 * loop_proc_time / MICROS_PER_SEC),
                           metrics->loop_count,
                           envinst->makecallback_cntr_),
      });
      int er = EnvList::Inst()->process_callbacks_msg_.send();
      CHECK_EQ(er, 0);
    }
    // Reset both conditions here so the next loop iteration can report
    // whether it's blocked.
    envinst->reported_blocked_ = false;
    envinst->blocked_body_created_ = false;
  }
}


void EnvInst::v8_gc_prologue_cb_(Isolate* isolate,
                                 GCType type,
                                 GCCallbackFlags flags,
                                 void* data) {
  EnvInst* envinst = static_cast<EnvInst*>(data);
  envinst->gc_start_ = uv_hrtime();
}


void EnvInst::v8_gc_epilogue_cb_(Isolate* isolate,
                                 GCType type,
                                 GCCallbackFlags flags,
                                 void* data) {
  MetricsStream::Type rm_type = MetricsStream::Type::kGcRegular;
  EnvInst* envinst = static_cast<EnvInst*>(data);
  double gc_dur = (uv_hrtime() - envinst->gc_start_) / 1000;

  uint64_t* gc_fields = envinst->gc_fields;

  gc_fields[kGcCount]++;
  if (type & (v8::kGCTypeMarkSweepCompact | v8::kGCTypeIncrementalMarking)) {
    gc_fields[kGcMajor]++;
    rm_type = MetricsStream::Type::kGcMajor;
  }
  if (flags & v8::kGCCallbackFlagCollectAllAvailableGarbage) {
    gc_fields[kGcFull]++;
    rm_type = MetricsStream::Type::kGcFull;
  }
  if (flags & v8::kGCCallbackFlagForced) {
    gc_fields[kGcForced]++;
    rm_type = MetricsStream::Type::kGcForced;
  }

  envinst->send_datapoint(
      rm_type,
      gc_dur,
      MetricsStream::GcDatapointAttrs{static_cast<uint8_t>(type)});
  envinst->gc_ring_.push_back(gc_dur);
}


int EnvInst::CustomCommand(std::string req_id,
                           std::string command,
                           std::string args,
                           custom_command_cb_sig cb,
                           void* data) {
  nsuv::ns_mutex::scoped_lock lock(custom_command_stor_map_lock_);
  auto iter = custom_command_stor_map_.emplace(
      req_id,
      CustomCommandStor { command, args, cb, data });

  if (iter.second == false) {
    return UV_EEXIST;
  }

  int err = nsolid::RunCommand(EnvInst::GetInst(thread_id_),
                               CommandType::EventLoop,
                               custom_command_,
                               req_id);
  if (err) {
    custom_command_stor_map_.erase(iter.first);
  }

  return err;
}


int EnvInst::CustomCommandResponse(const std::string& req_id,
                                   const char* value,
                                   bool is_return) {
  CustomCommandStor stor;
  {
    ns_mutex::scoped_lock lock(custom_command_stor_map_lock_);
    auto el = custom_command_stor_map_.extract(req_id);
    if (el.empty()) {
      return UV_ENOENT;
    }

    stor = std::move(el.mapped());
  }

  stor.cb(req_id,
          stor.command,
          0,
          { !is_return, is_return ? std::string() : value },
          { is_return, is_return ? value : std::string() },
          stor.data);
  return 0;
}


int EnvInst::GetSourceCode(int script_id,
                           const std::string& path,
                           std::string* code) {
  SourceCodeInfo info;
  {
    ns_mutex::scoped_lock lock(source_files_lock_);
    auto it = source_files_.find(script_id);
    if (it == source_files_.end()) {
      return UV_ENOENT;
    }

    info = it->second;
  }

  if (info.url != path) {
    return UV_ENOENT;
  }

  if (!info.code.empty()) {
    *code = info.code;
    return 0;
  }

  std::string real_path;
  if (info.is_esm && path.find("file://") == 0) {
    std::optional<std::string> p;
    auto file_url = ada::parse(path);
    CHECK(file_url);
    p = node::url::FileURLToPath(env_, *file_url);
    if (!p.has_value()) {
      return UV_ENOENT;
    }
    real_path = p.value();
  } else {
    real_path = path;
  }

  return ReadFileSync(code, real_path.c_str());;
}


void EnvInst::StoreSourceCode(int script_id,
                              v8::Local<v8::String> url,
                              v8::Local<v8::String> code,
                              bool is_esm) {
  if (url.IsEmpty() || code.IsEmpty()) {
    return;
  }

  ns_mutex::scoped_lock lock(source_files_lock_);
  auto pair = source_files_.try_emplace(script_id, SourceCodeInfo{});
  if (!pair.second) {
    return;
  }

  SourceCodeInfo& info = pair.first->second;
  info.url = *Utf8Value(isolate_, url);
  if (is_esm && info.url.find("file://") != 0) {
    // If the URL is not a file URL, store the code.
    info.code = *Utf8Value(isolate_, code);
  }

  info.is_esm = is_esm;
}


EnvList::EnvList(): info_(nlohmann::json()) {
  int er;
  // Create event loop and new thread to run EnvList commands.
  uv_loop_init(&thread_loop_);
  er = process_callbacks_msg_.init(&thread_loop_, process_callbacks_, this);
  CHECK_EQ(er, 0);
  er = flush_queues_msg_.init(&thread_loop_, flush_queues_, this);
  CHECK_EQ(er, 0);
  er = log_written_msg_.init(&thread_loop_, log_written_cb_, this);
  CHECK_EQ(er, 0);
  er = removed_env_msg_.init(&thread_loop_, removed_env_cb_, this);
  CHECK_EQ(er, 0);
  er = blocked_loop_timer_.init(&thread_loop_);
  CHECK_EQ(er, 0);
  er = metrics_window_timer_.init(&thread_loop_);
  CHECK_EQ(er, 0);
  er = map_lock_.init(true);
  CHECK_EQ(er, 0);
  er = command_lock_.init(true);
  CHECK_EQ(er, 0);
  er = info_lock_.init(true);
  CHECK_EQ(er, 0);
  er = configuration_lock_.init(true);
  CHECK_EQ(er, 0);
  er = exit_lock_.init(true);
  CHECK_EQ(er, 0);
  continuous_profiler_ = std::make_shared<ContinuousProfiler>(&thread_loop_);
  er = thread_.create(env_list_routine_, this);
  CHECK_EQ(er, 0);
}


EnvList::~EnvList() {
  int er;

  is_alive_.store(false, std::memory_order_relaxed);
  er = removed_env_msg_.send();
  CHECK_EQ(er, 0);
  er = thread_.join();
  CHECK_EQ(er, 0);

  uv_loop_close(&thread_loop_);
}


EnvList* EnvList::Inst() {
  static EnvList env_list_;
  return &env_list_;
}


std::string EnvList::AgentId() {
  return agent_id_;
}

void EnvList::OnConfigurationHook(
      void* data,
      internal::on_configuration_hook_proxy_sig proxy,
      internal::deleter_sig deleter) {
  nlohmann::json config = current_config();

  on_config_hook_list_.push_back(
    { proxy, nsolid::internal::user_data(data, deleter) });
  if (!config.is_null())
    nsolid::QueueCallback(proxy, config.dump(), data);
}


void EnvList::OnLogWriteHook(
      void* data,
      internal::on_log_write_hook_proxy_sig proxy,
      internal::deleter_sig deleter) {
  on_log_write_hook_list_.push_back(
    { proxy, nsolid::internal::user_data(data, deleter) });
}


void EnvList::EnvironmentCreationHook(
      void* data,
      internal::thread_added_hook_proxy_sig proxy,
      internal::deleter_sig deleter) {
  EnvHookStor stor { proxy, nsolid::internal::user_data(data, deleter) };

  std::map<uint64_t, SharedEnvInst> env_map;
  {
    // Copy the envinst map so we don't need to keep it locked the entire time.
    ns_mutex::scoped_lock lock(map_lock_);
    env_map = env_map_;
  }

  // Call the creation hook for all EnvInst that are alive.
  for (auto entry : env_map) {
    auto envinst_sp = entry.second;
    EnvInst::Scope scp(envinst_sp);
    if (scp.Success()) {
      proxy(envinst_sp, data);
    }
  }

  env_creation_list_.push_back(std::move(stor));
}


void EnvList::EnvironmentDeletionHook(
    void* data,
    internal::thread_removed_hook_proxy_sig proxy,
    internal::deleter_sig deleter) {
  env_deletion_list_.push_back(
    { proxy, nsolid::internal::user_data(data, deleter) });
}


int EnvList::QueueCallback(q_cb_sig cb, void* data) {
  queued_cb_q_.enqueue({ cb, data });
  return process_callbacks_msg_.send();
}

void EnvList::OnBlockedLoopHook(
    uint64_t threshold,
    void* data,
    internal::on_block_loop_hook_proxy_sig proxy,
    internal::deleter_sig deleter) {
  blocked_hooks_list_.replace_if(
    [proxy](const BlockedLoopStor& stor) {
      return stor.cb == proxy;
    },
    { threshold, proxy, nsolid::internal::user_data(data, deleter) });
  refresh_min_blocked_threshold();
}

void EnvList::OnUnblockedLoopHook(
    void* data,
    internal::on_unblock_loop_hook_proxy_sig proxy,
    internal::deleter_sig deleter) {
  // Using BlockedLoopStor because it's easier than duplicating a bunch of code,
  // but that means some value needs to be passed in for threshold.
  unblocked_hooks_list_.replace_if(
    [proxy](const BlockedLoopStor& stor) {
      return stor.cb == proxy;
    },
    { 0, proxy, nsolid::internal::user_data(data, deleter) });
}


int EnvList::QueueCallback(q_cb_sig cb, uint64_t timeout, void* data) {
  QCbTimeoutStor* stor = new (std::nothrow) QCbTimeoutStor({
      cb,
      data,
      q_cb_timeout_cb_,
      timeout,
      uv_hrtime() });
  if (stor == nullptr)
    return UV_ENOMEM;
  q_cb_create_timeout_.enqueue(stor);
  return process_callbacks_msg_.send();
}


std::string EnvList::CurrentConfig() {
  ns_mutex::scoped_lock lock(configuration_lock_);
  return current_config_.dump();
}


nlohmann::json EnvList::CurrentConfigJSON() {
  ns_mutex::scoped_lock lock(configuration_lock_);
  return current_config_;
}


void EnvList::refresh_min_blocked_threshold() {
  uint64_t min_threshold = UINT64_MAX;

  blocked_hooks_list_.for_each([&min_threshold](const BlockedLoopStor& stor) {
    min_threshold = std::min(min_threshold, stor.threshold);
  });

  min_blocked_threshold_ = min_threshold;
}


void EnvList::AddEnv(Environment* env) {
  SharedEnvInst envinst_sp = EnvInst::Create(env);

  {
    ns_mutex::scoped_lock lock(map_lock_);
    if (env->is_main_thread()) {
      main_thread_id_ = env->thread_id();
    }
    env_map_.emplace(env->thread_id(), envinst_sp);
  }

  {
    ns_mutex::scoped_lock lock(envinst_sp->startup_times_lock_);
    const AliasedFloat64Array& ps = env->performance_state()->milestones;
    double val;
#define V(name, str)                                                           \
    if (std::string(str) != "timeOriginTimestamp") {                           \
      val = ps[performance::NODE_PERFORMANCE_MILESTONE_##name];                \
      if (val > 0)                                                             \
        envinst_sp->startup_times_.insert({                                    \
          get_startuptime_name(str), static_cast<uint64_t>(val) });            \
    }
NODE_PERFORMANCE_MILESTONES(V)
#undef V
  }

  // Add this instance to env. It's alright to add it directly since the
  // lifetime of EnvInst is always greater than the lifetime of Environment.
  env->envinst_ = envinst_sp;

  // Add GC callbacks to track all types of GC events.
  env->isolate()->AddGCPrologueCallback(EnvInst::v8_gc_prologue_cb_,
                                        envinst_sp.get());
  env->isolate()->AddGCEpilogueCallback(EnvInst::v8_gc_epilogue_cb_,
                                        envinst_sp.get());

  // Run EnvironmentCreationHook callbacks.
  env_creation_list_.for_each([envinst_sp](auto& stor) {
    stor.cb(envinst_sp, stor.data.get());
  });
}


void EnvList::RemoveEnv(Environment* env) {
  SharedEnvInst envinst_sp = env->envinst_;
  CHECK_NOT_NULL(envinst_sp);

  // Erase this instance from the global map so it can no longer be accessed.
  {
    ns_mutex::scoped_lock lock(map_lock_);
#if defined(DEBUG)
    auto it = env_map_.find(env->thread_id());
    CHECK(it != env_map_.end());
    CHECK_EQ(envinst_sp, it->second);
#endif
    // Remove the main thread id if the main thread is being removed.
    if (main_thread_id_ == env->thread_id()) {
      main_thread_id_ = 0xFFFFFFFFFFFFFFFF;
    }
    env_map_.erase(env->thread_id());
  }

  // End any pending CPU profiles. This has to be done before removing the
  // EnvList from env_map_ so the checks in StopProfilingSync() pass.
  NSolidCpuProfiler::Inst()->StopProfilingSync(envinst_sp);
  heap_snapshot_.StopTrackingHeapObjectsSync(envinst_sp);
  heap_snapshot_.StopSamplingProfilerSync(envinst_sp);

  // Remove the GC prologue and epilogue callbacks just to be safe.
  envinst_sp->env()->isolate()->RemoveGCPrologueCallback(
      EnvInst::v8_gc_prologue_cb_, envinst_sp.get());
  envinst_sp->env()->isolate()->RemoveGCEpilogueCallback(
      EnvInst::v8_gc_epilogue_cb_, envinst_sp.get());

  // End any pending spans and notify the user.
  if (env->is_main_thread()) {
    tracer_.endPendingSpans();
  }

  // Notify the user that the Environment is shutting down. Do this before all
  // the fields are erased so they can collect the last bit of data.
  env_deletion_list_.for_each([&envinst_sp](auto& stor) {
    stor.cb(envinst_sp, stor.data.get());
  });

  // Cleanup the RunCommand queues just to be sure no dangling SharedEnvInst
  // references are left after the Environment is gone and the EnvInst instance
  // can be deleted.
  EnvInst::CmdQueueStor stor;
  while (envinst_sp->eloop_cmds_q_.dequeue(stor)) {
    stor.cb(stor.envinst_sp, stor.data);
  }

  while (envinst_sp->interrupt_cb_q_.dequeue(stor)) {
    stor.cb(stor.envinst_sp, stor.data);
  }

  while (envinst_sp->interrupt_only_cb_q_.dequeue(stor)) {
    stor.cb(stor.envinst_sp, stor.data);
  }

  // Don't allow execution to continue in case a RunCommand() is running in
  // another thread since they might need access to Environment specific
  // resources (like the Isolate) that won't be valid after this returns.
  EnvInst::Scope lock(envinst_sp);
  CHECK(lock.Success());

  // Don't reset isolate_ or event_loop_ because those are returned as constexpr
  // and only accessed from another thread if the env still exists and has been
  // Scope locked.
  envinst_sp->env_.store(nullptr, std::memory_order_relaxed);

  // Remove the instance from env
  env->envinst_.reset();
}


std::string EnvList::GetInfo() {
  ns_mutex::scoped_lock lock(info_lock_);
  return info_.dump();
}


void EnvList::StoreInfo(const json& info) {
  {
    ns_mutex::scoped_lock lock(info_lock_);
    CHECK(info.is_object());
    info_ = info;
  }

  otlp::InvalidateMetricsResource();
}


void EnvList::StoreInfo(const std::string& info) {
  json parsed = nlohmann::json::parse(info, nullptr, false);
  CHECK(!parsed.is_discarded());
  StoreInfo(parsed);
}


void EnvList::validate_trace_sample_rate(nlohmann::json* config) {
  auto incoming_it = config->find("traceSampleRate");
  if (incoming_it == config->end()) {
    return;
  }

  if (!incoming_it->is_number()) {
    config->erase(incoming_it);
    return;
  }

  double candidate = *incoming_it;
  if (!std::isfinite(candidate) || candidate < 0.0 || candidate > 1.0) {
    config->erase(incoming_it);
  }
}


void EnvList::validate_config(nlohmann::json* config) {
  for (const char* key : {"assetsEnabled",
                          "contCpuProfile",
                          "disableIpv6",
                          "disablePackageScan",
                          "disableSnapshots",
                          "iisNode",
                          "pauseMetrics",
                          "promiseTracking",
                          "redactSnapshots",
                          "tracingEnabled",
                          "trackGlobalPackages"}) {
    auto it = config->find(key);
    if (it != config->end() && !it->is_null() && !it->is_boolean()) {
      config->erase(it);
    }
  }

  validate_trace_sample_rate(config);
  auto it = config->find("interval");
  if (it != config->end() &&
      (!it->is_number() || it->get<double>() < 1 ||
       it->get<double>() > 9007199254740991.0 ||
       std::floor(it->get<double>()) != it->get<double>())) {
    config->erase(it);
  }

  it = config->find("contCpuProfileInterval");
  if (it != config->end() &&
      (!it->is_number_integer() || it->get<double>() <= 0 ||
       it->get<double>() > 9007199254740991.0)) {
    fprintf(stderr, "N|Solid warning: invalid contCpuProfileInterval\n");
    config->erase(it);
  }
}


void EnvList::UpdateConfig(const nlohmann::json& config) {
  if (!config.is_object()) {
    return;
  }

  nlohmann::json curr;
  nlohmann::json old;
  nlohmann::json validated_config = config;

  {
    ns_mutex::scoped_lock lock(configuration_lock_);
    old = current_config_;

    validate_config(&validated_config);
    // Rejected fields must not initialize the configuration.
    if (!config.empty() && validated_config.empty()) {
      return;
    }

    current_config_.merge_patch(validated_config);
    curr = current_config_;
    auto it = curr.find("interval");
    if (it != curr.end()) {
      metrics_window_interval_.store(it->get<uint64_t>(),
                                     std::memory_order_relaxed);
    }
  }

  auto diff = nlohmann::json::diff(old, curr);
  // If the actual configuration hasn't changed, don't call the hook
  if (!diff.empty()) {
    current_config_version_++;
    nlohmann::json::const_iterator it =
        validated_config.find("promiseTracking");
    if (it != validated_config.cend()) {
      bool tracking = it->is_boolean() && it->get<bool>();
      PromiseTracking(tracking);
    }

    if (old.empty() ||
        utils::find_any_fields_in_diff(diff, { "/assetsEnabled",
                                               "/contCpuProfile",
                                               "/contCpuProfileInterval" })) {
      bool assetsEnabled = true;
      bool contCpuProfile = false;
      uint64_t contCpuProfileInterval = kDefaultContCpuProfileIntervalMs;

      it = curr.find("assetsEnabled");
      if (it != curr.end() && it->is_boolean()) {
        assetsEnabled = it->get<bool>();
      }

      if (assetsEnabled) {
        it = curr.find("contCpuProfile");
        if (it != curr.end() && it->is_boolean()) {
          contCpuProfile = it->get<bool>();
        }

        it = curr.find("contCpuProfileInterval");
        if (it != curr.end() && !it->is_null()) {
          contCpuProfileInterval = it->get<uint64_t>();
        }
      }

      // Update the continuous profiler with the new configuration
      update_continuous_profiler(contCpuProfile, contCpuProfileInterval);
    }

    it = config.find("otlp");
    if (it != config.end() && !it->is_null()) {
      otlp::OTLPAgent::Inst()->start();
    }

    it = config.find("statsd");
    if (it != config.end() && !it->is_null()) {
      statsd::StatsDAgent::Inst()->start();
    }

    it = config.find("grpc");
    auto saas = config.find("saas");
    if ((it != config.end() && !it->is_null()) ||
        (saas != config.end() && !saas->is_null())) {
      grpc::SharedGrpcAgent agent = grpc::GrpcAgent::Inst();
      if (agent != nullptr) {
        agent->start();
      }
    }

    it = curr.find("traceSampleRate");
    DCHECK(it == curr.end() || it->is_number());
    if (it != curr.end() && it->is_number()) {
      update_tracing_sample_rate(*it);
    }

    // If tags have changed, update info_ accordingly
    it = config.find("tags");
    if (it != config.end()) {
      json info;
      {
        ns_mutex::scoped_lock info_lock(info_lock_);
        info = info_;
      }
      if (!info.is_object())
        info = json::object();
      info["tags"] = *it;
      StoreInfo(info);
    }

    on_config_string_q_.enqueue(curr.dump());
    int er = process_callbacks_msg_.send();
    CHECK_EQ(er, 0);
  }
}


void EnvList::UpdateConfig(const std::string& config_s) {
  auto config = nlohmann::json::parse(config_s, nullptr, false);
  UpdateConfig(config);
}

void EnvList::SetHistogramConsumerActive(bool active, bool otlp) {
  auto& consumer =
      otlp ? otlp_histogram_consumer_active_ : grpc_histogram_consumer_active_;
  consumer.store(active, std::memory_order_release);
  if (!active) {
    getAllEnvInst([otlp](SharedEnvInst envinst_sp) {
      ns_mutex::scoped_lock lock(envinst_sp->histogram_snapshots_lock_);
      auto& pending = otlp ? envinst_sp->otlp_histogram_snapshots_
                           : envinst_sp->grpc_histogram_snapshots_;
      pending.clear();
    });
  }
}

void EnvList::SetupExitHandlers() {
  // Handle uncaught throws in C++
  std::set_terminate(exit_handler_);
  // Aborts (process.abort(), fatal errors, running out of memory, failed
  // checks) end the process without running the exit hooks: report them, then
  // let the handler from before print its backtraces and abort.
  if (prev_abort_handler_ == nullptr) {
    prev_abort_handler_ = node::GetAbortHandler();
    node::SetAbortHandler(abort_handler_);
  }
#ifdef __POSIX__
  // Setup Signal Handlers
  signal_handlers_enabled_.store(true, std::memory_order_relaxed);
  SetupSignalHandler(SIGINT);
  SetupSignalHandler(SIGTERM);
  SetupSignalHandler(SIGHUP);
#endif
}


void EnvList::SetExitCode(int code) {
  exit_code_ = code;
}


void EnvList::AtExitHook(at_exit_sig cb,
                         void* data,
                         internal::deleter_sig deleter) {
  at_exit_hook_list_.push_back(
    { cb, nsolid::internal::user_data(data, deleter) });
}


void EnvList::DoSetExitError(v8::Isolate* isolate,
                             const v8::Local<v8::Value>& error,
                             const v8::Local<v8::Message>& message,
                             std::string* msg,
                             std::string* stack) {
  CHECK(isolate->InContext());
  Local<Context> context = isolate->GetCurrentContext();
  Environment* env = Environment::GetCurrent(context);

  if (!error.IsEmpty() && error->IsObject()) {
    auto stack_mv = error.As<Object>()->Get(env->context(),
                                            env->stack_string());
    if (!stack_mv.IsEmpty()) {
      node::Utf8Value stack_val(isolate, stack_mv.ToLocalChecked());
      *stack = *stack_val;
    }
  }

  Local<Value> message_v;
  if (!message.IsEmpty()) {
    message_v = message->Get();
  } else if (!error.IsEmpty() && error->IsObject()) {
    auto message_mv = error.As<Object>()->Get(env->context(),
                                              env->message_string());
    if (!message_mv.IsEmpty()) {
      message_v = message_mv.ToLocalChecked();
    }
  }

  if (!message_v.IsEmpty() && !message_v->IsUndefined()) {
    node::Utf8Value message_val(isolate, message_v);
    *msg = *message_val;
  }
}


void EnvList::SetExitError(Isolate* isolate,
                           const Local<Value>& error,
                           const Local<Message>& message) {
  std::string msg;
  std::string stack;
  DoSetExitError(isolate, error, message, &msg, &stack);
  ns_mutex::scoped_lock lock(exit_lock_);
  exit_error_ =
    std::make_unique<std::tuple<std::string, std::string>>(msg, stack);
}


void EnvList::SetSavedExitError(Isolate* isolate,
                                const Local<Value>& error) {
  Local<Message> message;
  std::string msg;
  std::string stack;
  DoSetExitError(isolate, error, message, &msg, &stack);
  ns_mutex::scoped_lock lock(exit_lock_);
  saved_exit_error_ =
    std::make_unique<std::tuple<std::string, std::string>>(msg, stack);
}


void EnvList::ClearSavedExitError() {
  ns_mutex::scoped_lock lock(exit_lock_);
  saved_exit_error_.reset(nullptr);
}

void EnvList::SetFatalExit(const char* location, const char* message) {
#ifdef __POSIX__
  // An abort ends the process by SIGABRT: like other signals, it's the code.
  exit_signal_ = SIGABRT;
  exit_code_ = SIGABRT;
#else
  exit_code_ = static_cast<int>(ExitCode::kAbort);
#endif
  // What Node prints for fatal errors and for running out of memory.
  std::string what;
  if (message != nullptr) {
    what = "FATAL ERROR: ";
    if (location != nullptr) {
      what += location;
      what += " ";
    }
    what += message;
  } else {
    what = "Aborted";
    if (location != nullptr) {
      what += " at ";
      what += location;
    }
  }
  // Empty when out of memory, or when this thread runs no JS.
  std::string stack =
      node::GetCurrentStackTraceString(v8::Isolate::TryGetCurrent());
  ns_mutex::scoped_lock lock(exit_lock_);
  // An uncaught error the process is already dying of says more.
  if (exit_error_) {
    return;
  }
  exit_error_ =
      std::make_unique<std::tuple<std::string, std::string>>(what, stack);
}

int EnvList::GetExitCode() const {
  return exit_code_;
}

int EnvList::GetExitSignal() const {
  return exit_signal_;
}

std::tuple<std::string, std::string>* EnvList::GetExitError() {
  ns_mutex::scoped_lock lock(exit_lock_);
  return exit_error_ ? exit_error_.get() : saved_exit_error_.get();
}


void EnvList::PromiseTracking(bool promiseTracking) {
  decltype(env_map_) env_map;
  {
    // Copy the envinst map so we don't need to keep it locked the entire time.
    ns_mutex::scoped_lock lock(map_lock_);
    env_map = env_map_;
  }

  for (auto& entry : env_map) {
    SharedEnvInst envinst_sp = entry.second;
    EnvInst::Scope lock(envinst_sp);
    if (!lock.Success())
      continue;

    if (envinst_sp->env()->nsolid_track_promises_fn().IsEmpty())
      continue;

    int er = EnvInst::RunCommand(
      envinst_sp,
      promiseTracking ? enable_promise_tracking_ : disable_promise_tracking_,
      nullptr,
      CommandType::InterruptOnly);
    if (er) {
      // Nothing to do here, really.
    }
  }
}


void EnvList::WriteLogLine(SharedEnvInst envinst, LogWriteInfo info) {
  size_t s =
    EnvList::Inst()->on_log_write_q_.enqueue({ envinst, std::move(info) });
  // Might call send() when logs are being processed, but false positives
  // are okay.
  if (s == 1) {
    int er = EnvList::Inst()->log_written_msg_.send();
    CHECK_EQ(er, 0);
  }
}


void EnvList::UpdateTracingFlags(uint32_t flags) {
  decltype(env_map_) env_map;
  {
    // Copy the envinst map so we don't need to keep it locked the entire time.
    ns_mutex::scoped_lock lock(map_lock_);
    env_map = env_map_;
  }

  for (auto& entry : env_map) {
    SharedEnvInst envinst_sp = entry.second;
    EnvInst::Scope lock(envinst_sp);
    if (!lock.Success())
      continue;

    int er = RunCommand(envinst_sp,
                        CommandType::InterruptOnly,
                        update_tracing_flags,
                        flags);
    if (er) {
      // Nothing to do here, really.
    }
  }
}

void EnvList::update_continuous_profiler(bool enabled, uint64_t interval) {
  if (enabled) {
    continuous_profiler_->Enable(interval);
  } else {
    continuous_profiler_->Disable();
  }
}

void EnvList::update_tracing_sample_rate(double rate) {
  trace_sample_rate_.store(rate);
  decltype(env_map_) env_map;
  {
    // Copy the envinst map so we don't need to keep it locked the entire time.
    ns_mutex::scoped_lock lock(map_lock_);
    env_map = env_map_;
  }

  for (auto& entry : env_map) {
    SharedEnvInst envinst = entry.second;
    USE(RunCommand(envinst,
                   CommandType::InterruptOnly,
                   +[](SharedEnvInst envinst_sp, double rate) {
                     envinst_sp->trace_sample_rate_ = rate;
                   },
                   rate));
  }
}


void EnvList::getAllEnvInst(std::function<void(SharedEnvInst)> cb) {
  std::map<uint64_t, SharedEnvInst> env_map;
  {
    ns_mutex::scoped_lock lock(map_lock_);
    env_map = env_map_;
  }
  for (const auto& pair : env_map) {
    cb(pair.second);
  }
}


void EnvList::datapoint_cb_(std::queue<MetricsStream::Datapoint>&& q) {
  // It runs in the nsolid thread
  if (q.empty()) {
    return;
  }
  MetricsStream::metrics_stream_bucket bucket;
  bucket.reserve(q.size());
  while (!q.empty()) {
    MetricsStream::Datapoint& dp = q.front();
    auto envinst_sp = EnvInst::GetInst(dp.thread_id);
    if (envinst_sp != nullptr)
      envinst_sp->add_metric_datapoint_(dp.type, dp.value, dp.attrs);

    bucket.emplace_back(std::move(dp));
    q.pop();
  }

  EnvList::Inst()->metrics_stream_hook_list_.for_each([&](auto& stor) {
    MetricsStream::metrics_stream_bucket filtered_bucket;
    std::copy_if(bucket.begin(),
                 bucket.end(),
                 std::back_inserter(filtered_bucket),
                 [&stor](const MetricsStream::Datapoint& dp) {
                   return static_cast<uint32_t>(dp.type) & stor.flags;
                 });
    stor.cb(stor.stream, filtered_bucket, stor.data.get());
  });
}

void EnvInst::send_datapoint(MetricsStream::Type type,
                             double value,
                             MetricsStream::DatapointAttrs attrs) {
  double ts = 0;
  if (has_metrics_stream_hooks_) {
    ts = GetCurrentTimeInMicroseconds() / 1000;
  }

  EnvList::Inst()->datapoints_q_.Enqueue(
      {thread_id_, ts, type, value, std::move(attrs)});
}

void EnvList::send_trace_data(SpanItem&& item) {
  span_item_q_.Enqueue(std::move(item));
}


void EnvList::get_blocked_loop_body_(SharedEnvInst envinst_sp, void*) {
  // It's possible that between queue'ing this callback and reaching this point
  // the event loop has become unblocked. If that's the case then there's no
  // need to generate the blocked stack trace.
  if (!envinst_sp->reported_blocked_)
    return;

  auto body = envinst_sp->GetOnBlockedBody();

  if (body.empty())
    return;

  EnvList* envlist = EnvList::Inst();
  envlist->blocked_loop_q_.enqueue({ envinst_sp, body });
  int er = envlist->process_callbacks_msg_.send();
  CHECK_EQ(er, 0);
  envinst_sp->blocked_body_created_ = true;
}

void EnvList::DoExit(bool on_signal) {
  bool expected = false;

  exiting_.compare_exchange_strong(expected, true);
  if (expected) {
    return;
  }

  // Stop profiling in the main thread if any in progress, but only if not due
  // to a terminating signal. Don't try to stop profiling inside a signal
  // handler because terrible things can happen, like crashes because the signal
  // handler started executing while in the middle of a GC cycle.
  bool profile_stopped = false;
  if (!on_signal) {
    SharedEnvInst envinst = GetEnvInst(main_thread_id_);
    int r1 = nsolid::CpuProfiler::StopProfileSync(envinst);
    int r2 = nsolid::Snapshot::StopTrackingHeapObjectsSync(envinst);
    int r3 = nsolid::Snapshot::StopSamplingSync(envinst);
    profile_stopped = r1 == 0 || r2 == 0 || r3 == 0;
  }

  if (!on_signal) {
    if (utils::are_threads_equal(uv_thread_self(), thread())) {
      flush_queues_(nullptr, this);
    } else if (flush_queues_msg_.send() == 0) {
      // Bound the wait if another callback prevents the loop from progressing.
      // Completion lives in EnvList so a late callback outlives this wait.
      uint64_t deadline = uv_hrtime() + 100 * 1000000;
      while (!queues_flushed_ && uv_hrtime() < deadline) {
        uv_sleep(1);
      }
    }
  }

  at_exit_hook_list_.for_each([&on_signal,
                               &profile_stopped](const AtExitStor& stor) {
    stor.cb(on_signal, profile_stopped, stor.data.get());
  });
}

void EnvList::exit_handler_() {
  EnvList* envlist = EnvList::Inst();
  CHECK_NOT_NULL(envlist);
  // std::terminate() aborts once this returns.
  envlist->SetFatalExit(nullptr, "terminate called: an uncaught C++ exception");
  envlist->DoExit(true);
}

// How long an abort waits for the exit hooks (the agents reporting the exit)
// before the process ends regardless.
constexpr uint64_t kAbortReportTimeoutMs = 10000;

// Ends the process if the exit hooks hang. It writes nothing first: stderr may
// be a pipe nobody reads, and a blocked write would keep the process alive.
static void abort_watchdog_(void*) {
  uv_sleep(kAbortReportTimeoutMs);
  ABORT_NO_BACKTRACE();
}

// Tests set this to take the path where the watchdog can't start.
static std::atomic<bool> fail_abort_watchdog_for_testing{false};

static void FailAbortWatchdogForTesting(const FunctionCallbackInfo<Value>&) {
  fail_abort_watchdog_for_testing = true;
}

void EnvList::abort_handler_(const char* location, const char* message) {
  EnvList* envlist = EnvList::Inst();
  envlist->SetFatalExit(location, message);
  // The process must end even if a hook can't finish (a lock the aborting
  // thread holds, say): a watchdog ends it after a while. It is never joined.
  // Without one, nothing would bound the hooks, or the previous handler's
  // backtraces on a stderr nobody reads, so the process ends at once.
  uv_thread_t watchdog;
  if (fail_abort_watchdog_for_testing ||
      uv_thread_create(&watchdog, abort_watchdog_, nullptr) != 0) {
    ABORT_NO_BACKTRACE();
  }
  // As for a signal, profiles aren't stopped: V8 may be out of memory, or this
  // may not be the main thread.
  envlist->DoExit(true);
  envlist->prev_abort_handler_(location, message);
}

#ifdef __POSIX__
void EnvList::signal_handler_(int signum, siginfo_t* info, void* ucontext) {
  EnvList* envlist = EnvList::Inst();
  envlist->SetExitCode(signum);
  envlist->exit_signal_ = signum;

  // SignalExit will re-raise the signal so remove the handler,
  // otherwise this will call ourself again
  struct sigaction act;
  memset(&act, '\0', sizeof(act));
  act.sa_handler = SIG_DFL;
  // Block SIGPROF during execution of the signal handler avoiding possible
  // crashes while CPU profiling
  sigaddset(&act.sa_mask, SIGPROF);
  int rc = sigaction(signum, &act, nullptr);
  if (rc < 0) {
    fprintf(stderr, "Fatal error setting signal handler (%d)\n", rc);
    exit(1);
  }

  // Avoid calling destructors on signal handlers, only bad things can happen
  envlist->DoExit(true);

  // Invoke node's fatal exit handler
  node::SignalExit(signum, info, ucontext);

  // The signal raised again ends the process once this handler returns, unless
  // the process is init (PID 1, as in a container without one), which ignores
  // it: it would run on with its agents stopped and its exit reported. End it
  // with the status a shell gives a death by that signal.
  if (getpid() == 1) {
    _exit(128 + signum);
  }
}

void EnvList::SetupSignalHandler(int signum) {
  if (!signal_handlers_enabled_.load(std::memory_order_relaxed)) return;
  if (signum != SIGINT && signum != SIGTERM && signum != SIGHUP) return;

  struct sigaction act;
  struct sigaction oldact;
  int rc;

  // If another handler is in place besides the node default handler, don't
  // replace it. If this is the case, it's probably libuv's handler which is
  // what fires SIG* events.  If user-code exits it will be handled by the
  // atexit handler instead of our signal handler.
  rc = sigaction(signum, nullptr, &oldact);
  if (rc < 0) {
    fprintf(stderr, "Fatal error checking signal handler state (%d)\n", rc);
    exit(1);
  }

  if (oldact.sa_handler == SIG_DFL || oldact.sa_sigaction == node::SignalExit) {
    memset(&act, '\0', sizeof(act));
    act.sa_sigaction = &signal_handler_;
    rc = sigaction(signum, &act, nullptr);
    if (rc < 0) {
      fprintf(stderr, "Fatal error setting signal handler (%d)\n", rc);
      exit(1);
    }
  }
}
#endif

void EnvList::flush_queues_(ns_async*, EnvList* envlist) {
  envlist->span_item_q_.flush();
  envlist->datapoints_q_.flush();
  envlist->queues_flushed_ = true;
}

void EnvList::process_callbacks_(ns_async*, EnvList* envlist) {
  // Prevent process.exit() to force exit the process while the command queue
  // is being processed.
  if (envlist->command_lock_.trylock() != 0) {
    // Let the exit flush run while the exiting thread holds command_lock_.
    CHECK_EQ(envlist->process_callbacks_msg_.send(), 0);
    return;
  }
  auto unlock = OnScopeLeave([envlist] { envlist->command_lock_.unlock(); });

  uint64_t interval =
      envlist->metrics_window_interval_.load(std::memory_order_relaxed);
  uint64_t repeat = uv_timer_get_repeat(reinterpret_cast<uv_timer_t*>(
      envlist->metrics_window_timer_.base_handle()));
  if (interval != repeat) {
    int er = envlist->metrics_window_timer_.start(
        metrics_window_cb_, interval, interval);
    CHECK_EQ(er, 0);
  }

  // Process all EnvList::QueueCallback calls.
  QCbStor envlist_stor;
  while (envlist->queued_cb_q_.dequeue(envlist_stor)) {
    envlist_stor.cb(envlist_stor.data);
  }

  // Process config update hooks.
  std::string config;
  while (envlist->on_config_string_q_.dequeue(config)) {
    envlist->on_config_hook_list_.for_each([&config](auto& stor) {
      stor.cb(config, stor.data.get());
    });
  }

  QCbTimeoutStor* to_stor = nullptr;
  while (envlist->q_cb_create_timeout_.dequeue(&to_stor)) {
    int64_t timeout =
      to_stor->timeout - (uv_hrtime() - to_stor->hrtime) / MICROS_PER_SEC;
    // If the amount of time that's passed since this was queued is greater
    // than the timeout time, then call the callback immediately.
    if (timeout < 0) {
      to_stor->timer_cb(nullptr, to_stor);
      continue;
    }
    // Here we create the timeout and set it using the delta in time as a
    // correction. The timer instance is closed and deleted in q_cb_timeout_cb_.
    ns_timer* timer = new ns_timer();
    int er = timer->init(&envlist->thread_loop_);
    CHECK_EQ(er, 0);
    er = timer->start(to_stor->timer_cb, timeout, 0, to_stor);
    timer->unref();
    CHECK_EQ(er, 0);
  }

  std::tuple<SharedEnvInst, std::string> blocked;
  while (envlist->blocked_loop_q_.dequeue(blocked)) {
    envlist->blocked_hooks_list_.for_each([&blocked](auto& stor) {
      stor.cb(std::get<SharedEnvInst>(blocked),
              std::get<std::string>(blocked),
              stor.data.get());
    });
  }

  std::tuple<SharedEnvInst, std::string> unblocked;
  while (envlist->unblocked_loop_q_.dequeue(unblocked)) {
    envlist->unblocked_hooks_list_.for_each([&unblocked](auto& stor) {
      stor.cb(std::get<SharedEnvInst>(unblocked),
              std::get<std::string>(unblocked),
              stor.data.get());
    });
  }
}


void EnvList::log_written_cb_(ns_async*, EnvList* envlist) {
  // Process written logs
  std::pair<SharedEnvInst, LogWriteInfo> log_line;
  while (envlist->on_log_write_q_.dequeue(log_line)) {
    envlist->on_log_write_hook_list_.for_each([&log_line](auto& stor) {
      stor.cb(log_line.first, log_line.second, stor.data.get());
    });
  }
}


// It's important to know when the the thread needs to shutdown b/c any
// registered users will need to receive their last set of metrics and a
// notification that it'll be their last.
void EnvList::removed_env_cb_(ns_async*, EnvList* envlist) {
  if (envlist->continuous_profiler_) {
    envlist->continuous_profiler_->Close();
    envlist->continuous_profiler_.reset();
  }
  envlist->removed_env_msg_.close();
  envlist->process_callbacks_msg_.close();
  envlist->flush_queues_msg_.close();
  envlist->log_written_msg_.close();
  envlist->blocked_loop_timer_.close();
  envlist->metrics_window_timer_.close();
}


void EnvList::env_list_routine_(ns_thread*, EnvList* envlist) {
  int er;
  USE(uv_thread_setname("NSolidThread"));
  er = envlist->blocked_loop_timer_.start(
      blocked_loop_timer_cb_, blocked_loop_interval, blocked_loop_interval);
  CHECK_EQ(er, 0);
  uint64_t interval =
      envlist->metrics_window_interval_.load(std::memory_order_relaxed);
  er = envlist->metrics_window_timer_.start(
      metrics_window_cb_, interval, interval);
  CHECK_EQ(er, 0);
  envlist->blocked_loop_timer_.unref();
  envlist->metrics_window_timer_.unref();
  // We initialize from the N|Solid thread and not the EnvList constructor as
  // DispatchQueue::Init() actually calls EnvList::Inst()
  er = envlist->datapoints_q_.Init(
      [](int er, DispatchQueue<MetricsStream::Datapoint>* q) {
    CHECK_EQ(er, 0);
    er = q->Start(datapoints_q_interval,
                  datapoints_q_max_size,
                  datapoint_cb_);
    CHECK_EQ(er, 0);
  });
  CHECK_EQ(er, 0);
  er = envlist->span_item_q_.Init([](int er, DispatchQueue<SpanItem>* q) {
    CHECK_EQ(er, 0);
  });
  CHECK_EQ(er, 0);
  envlist->continuous_profiler_->Initialize();
  er = uv_run(&envlist->thread_loop_, UV_RUN_DEFAULT);
  CHECK_EQ(er, 0);
}


void EnvList::blocked_loop_timer_cb_(ns_timer*) {
  EnvList* envlist = EnvList::Inst();
  // Adjust from milliseconds to nanoseconds.
  uint64_t min_threshold_ns = envlist->min_blocked_threshold_ * 1000000;
  std::list<SharedEnvInst> envinst_list;
  decltype(envlist->env_map_) env_map;

  // While this will use more memory, it'll also have the least amount of
  // impact when creating/destroying threads.
  {
    ns_mutex::scoped_lock lock(envlist->map_lock_);
    env_map = envlist->env_map_;
  }

  // Now that everything's been copied out, no need for the lock.
  for (auto& item : env_map) {
    auto envinst_sp = item.second;
    // TODO(trevnorris): REMOVE provider_times so libuv don't need to use the
    // floating patch.
    uint64_t exit_time = envinst_sp->provider_times().second;
    uint64_t now = uv_hrtime();
    uint64_t blocked_time = exit_time == 0 ? 0 : now - exit_time;

    if (blocked_time < min_threshold_ns || envinst_sp->reported_blocked_)
      continue;

    envinst_sp->blocked_busy_diff_ = blocked_time;
    envinst_list.push_back(envinst_sp);
  }

  // No threads are above the threshold. So return early.
  if (envinst_list.empty())
    return;

  // If the event loop has been blocked over the specified threshold then
  // queue a callback to run as an Interrupt from the event loop's thread and
  // generate the stack.
  {
    envlist->blocked_hooks_list_.for_each([&](auto& stor) {
      for (auto& envinst_sp : envinst_list) {
        uint64_t delay_ms = envinst_sp->blocked_busy_diff_ / 1000000;
        if (stor.threshold > delay_ms || envinst_sp->reported_blocked_)
          continue;
        // This needs to be set before calling RunCommand since V8 may call
        // the interrupt synchronously.
        envinst_sp->reported_blocked_ = true;
        // No need to check the return error. If the thread no longer exists
        // then there's nothing to do.
        EnvInst::RunCommand(envinst_sp,
                            get_blocked_loop_body_,
                            nullptr,
                            CommandType::Interrupt);
      }
    });
  }
}

// Close each metrics window by calculating percentiles and harvesting
// Latency histograms for exporters.
void EnvList::metrics_window_cb_(ns_timer*) {
  EnvList* envlist = EnvList::Inst();
  decltype(EnvList::env_map_) env_map;

  {
    // Copy the envinst map so we don't need to keep it locked the entire time.
    ns_mutex::scoped_lock lock(envlist->map_lock_);
    env_map = envlist->env_map_;
  }

  // Close the metrics window for each live EnvInst.
  for (auto entry : env_map) {
    auto envinst_sp = entry.second;
    const uint64_t window_end_ms = utils::ms_since_epoch();
    calculateHttpDnsPtiles(envinst_sp->dns_bucket_,
                           envinst_sp->dns_median_,
                           envinst_sp->dns99_ptile_);
    calculateHttpDnsPtiles(envinst_sp->client_bucket_,
                           envinst_sp->http_client_median_,
                           envinst_sp->http_client99_ptile_);
    calculateHttpDnsPtiles(envinst_sp->server_bucket_,
                           envinst_sp->http_server_median_,
                           envinst_sp->http_server99_ptile_);

    harvestHistogram(envinst_sp->http_client_hashmap_,
                     envinst_sp->http_client_hist_points_);
    harvestHistogram(envinst_sp->http_server_hashmap_,
                     envinst_sp->http_server_hist_points_);
    harvestHistogram(envinst_sp->dns_hashmap_, envinst_sp->dns_hist_points_);
    harvestHistogram(envinst_sp->gc_hashmap_, envinst_sp->gc_hist_points_);
    envlist->update_histogram_snapshots_(envinst_sp.get(), window_end_ms);
  }
}

// Queue completed histogram windows for exporters, merging old windows
// when the queue is full. Discard snapshots without an active consumer, but
// always advance the boundary so future windows start at the latest harvest.
void EnvList::update_histogram_snapshots_(EnvInst* envinst,
                                          uint64_t window_end_ms) {
  ns_mutex::scoped_lock lock(envinst->histogram_snapshots_lock_);
  auto update = [&](std::deque<HistogramSnapshot>& snapshots, bool active) {
    if (!active) {
      snapshots.clear();
      return;
    }
    if (snapshots.size() >= kHistogramSnapshotQueueLimit) {
      auto first = snapshots.begin();
      auto second = std::next(first);
      MergeHistogramPoints(first->client_points, second->client_points);
      MergeHistogramPoints(first->server_points, second->server_points);
      MergeHistogramPoints(first->dns_points, second->dns_points);
      MergeHistogramPoints(first->gc_points, second->gc_points);
      first->end_timestamp_ms = second->end_timestamp_ms;
      snapshots.erase(second);
    }
    snapshots.push_back({envinst->histogram_window_end_ms_,
                         window_end_ms,
                         envinst->http_client_hist_points_,
                         envinst->http_server_hist_points_,
                         envinst->dns_hist_points_,
                         envinst->gc_hist_points_});
  };
  update(envinst->grpc_histogram_snapshots_,
         grpc_histogram_consumer_active_.load(std::memory_order_acquire));
  update(envinst->otlp_histogram_snapshots_,
         otlp_histogram_consumer_active_.load(std::memory_order_acquire));
  envinst->histogram_window_end_ms_ = window_end_ms;
}

void EnvList::promise_tracking_(SharedEnvInst envinst_sp, bool track) {
  Environment* env = envinst_sp->env();
  if (env->nsolid_track_promises_fn().IsEmpty() ||
      !envinst_sp->can_call_into_js()) {
    return;
  }

  Isolate* isolate = envinst_sp->isolate();
  HandleScope handle_scope(isolate);
  Context::Scope context_scope(env->context());
  Local<Value> argv[] = {
    v8::Boolean::New(isolate, track)
  };

  // We don't care if Call throws or exits. So ignore the return value.
  env->nsolid_track_promises_fn()->Call(env->context(),
                                        env->process_object(),
                                        arraysize(argv),
                                        argv).FromMaybe(Local<Value>());
}


void EnvList::enable_promise_tracking_(SharedEnvInst envinst_sp, void*) {
  EnvList::promise_tracking_(envinst_sp, true);
}


void EnvList::disable_promise_tracking_(SharedEnvInst envinst_sp, void*) {
  EnvList::promise_tracking_(envinst_sp, false);
}


void EnvList::update_tracing_flags(SharedEnvInst envinst_sp, uint32_t flags) {
  Isolate* isolate = Isolate::TryGetCurrent();
  DCHECK_EQ(envinst_sp->isolate(), isolate);

  // update flags
  envinst_sp->trace_flags_ = flags;

  Environment* env = envinst_sp->env();
  if (env->nsolid_toggle_tracing_fn().IsEmpty() ||
      !envinst_sp->can_call_into_js()) {
    return;
  }

  HandleScope handle_scope(isolate);
  Context::Scope context_scope(env->context());
  Local<Value> argv[] = {
    Uint32::New(isolate, flags)
  };

  // We don't care if Call throws or exits. So ignore the return value.
  env->nsolid_toggle_tracing_fn()->Call(env->context(),
                                        env->process_object(),
                                        arraysize(argv),
                                        argv).FromMaybe(Local<Value>());
}

void EnvList::q_cb_timeout_cb_(nsuv::ns_timer* handle, QCbTimeoutStor* ptr) {
  QCbTimeoutStor* stor = static_cast<QCbTimeoutStor*>(ptr);
  stor->cb(stor->data);
  // This callback may be called manually, so check if handle is nullptr.
  if (handle)
    handle->close_and_delete();
  delete stor;
}

void EnvInst::custom_command_(SharedEnvInst envinst_sp,
                              const std::string req_id) {
  auto error_cb = [](const std::string& req_id,
                     const CustomCommandStor& stor,
                     int err,
                     SharedEnvInst& envinst_sp) {
    {
      ns_mutex::scoped_lock lock(envinst_sp->custom_command_stor_map_lock_);
      if (envinst_sp->custom_command_stor_map_.erase(req_id) == 0) return;
    }
    stor.cb(req_id,
            stor.command,
            err,
            {false, std::string()},
            {false, std::string()},
            stor.data);
  };

  CustomCommandStor stor;
  {
    ns_mutex::scoped_lock lock(envinst_sp->custom_command_stor_map_lock_);
    auto it = envinst_sp->custom_command_stor_map_.find(req_id);
    CHECK_NE(it, envinst_sp->custom_command_stor_map_.end());
    stor = it->second;
  }

  Environment* env = envinst_sp->env();
  if (env->nsolid_on_command_fn().IsEmpty() ||
      !envinst_sp->can_call_into_js()) {
    error_cb(req_id, stor, UV_EINVAL, envinst_sp);
    return;
  }

  Isolate* isolate = envinst_sp->isolate();
  HandleScope handle_scope(isolate);
  Context::Scope context_scope(env->context());
  Local<Value> argv[] = {
    v8::String::NewFromUtf8(
      isolate,
      req_id.c_str(),
      NewStringType::kNormal).ToLocalChecked(),
    v8::String::NewFromUtf8(
      isolate,
      stor.command.c_str(),
      NewStringType::kNormal).ToLocalChecked(),
    v8::String::NewFromUtf8(
      isolate,
      stor.args.c_str(),
      NewStringType::kNormal).ToLocalChecked()
  };

  v8::TryCatch try_catch(isolate);
  Local<Value> ret;
  int32_t r;
  if (!env->nsolid_on_command_fn()
           ->Call(env->context(), env->process_object(), arraysize(argv), argv)
           .ToLocal(&ret) ||
      !ret->Int32Value(env->context()).To(&r)) {
    error_cb(req_id, stor, UV_EINVAL, envinst_sp);
    return;
  }
  if (r != 0) {
    error_cb(req_id, stor, r, envinst_sp);
  }
}


void EnvInst::CustomCommandReqWeakCallback(
    const WeakCallbackInfo<EnvInst::CustomCommandGlobalReq>& info) {
  EnvInst* envinst = GetEnvLocalInst(info.GetIsolate());
  std::unique_ptr<CustomCommandGlobalReq> req(info.GetParameter());
  CHECK_NOT_NULL(req);
  if (envinst) {
    ns_mutex::scoped_lock lock(envinst->custom_command_stor_map_lock_);
    envinst->custom_command_stor_map_.erase(req->req_id);
  }
}

void EnvInst::add_metric_datapoint_(MetricsStream::Type type,
                                    double value,
                                    MetricsStream::DatapointAttrs attrs) {
  DCHECK(utils::are_threads_equal(uv_thread_self(), EnvList::Inst()->thread()));
  const bool histogram_active =
      EnvList::Inst()->grpc_histogram_consumer_active_.load(
          std::memory_order_acquire) ||
      EnvList::Inst()->otlp_histogram_consumer_active_.load(
          std::memory_order_acquire);
  switch (type) {
    case MetricsStream::Type::kDns:
    {
      dns_bucket_.push_back(value);
      auto* dns = std::get_if<MetricsStream::DnsDatapointAttrs>(&attrs);
      if (dns && histogram_active) {
        opentelemetry::sdk::metrics::MetricAttributes metric_attrs;
        if (!dns->question_name.empty()) {
          metric_attrs.insert({"dns.question.name", dns->question_name});
        }
        if (!dns->error_type.empty()) {
          metric_attrs.insert({"error.type", dns->error_type});
        }
        AggregateHistogram(
            dns_hashmap_.get(), value / 1000, std::move(metric_attrs));
      }
    }
    break;
    case MetricsStream::Type::kHttpClient:
    {
      auto* http = std::get_if<MetricsStream::HttpDatapointAttrs>(&attrs);
      // Keep no-response failures out of the legacy percentile series.
      if (!http || http->status_code != 0) {
        client_bucket_.push_back(value);
      }
      if (http && histogram_active) {
        AggregateHistogram(http_client_hashmap_.get(),
                           value / 1000,
                           BuildMetricAttributes(*http, type));
      }
    }
    break;
    case MetricsStream::Type::kHttpServer:
    {
      server_bucket_.push_back(value);
      auto* http = std::get_if<MetricsStream::HttpDatapointAttrs>(&attrs);
      if (http && histogram_active) {
        AggregateHistogram(http_server_hashmap_.get(),
                           value / 1000,
                           BuildMetricAttributes(*http, type));
      }
    }
    break;
    case MetricsStream::Type::kGcForced:
    case MetricsStream::Type::kGcFull:
    case MetricsStream::Type::kGcMajor:
    case MetricsStream::Type::kGcRegular:
    case MetricsStream::Type::kGc: {
      auto* gc = std::get_if<MetricsStream::GcDatapointAttrs>(&attrs);
      if (!gc || !histogram_active) break;
      const char* gc_type;
      switch (gc->type) {
        case v8::kGCTypeScavenge:
        case v8::kGCTypeMinorMarkSweep:
          gc_type = "minor";
          break;
        case v8::kGCTypeMarkSweepCompact:
          gc_type = "major";
          break;
        case v8::kGCTypeIncrementalMarking:
          gc_type = "incremental";
          break;
        case v8::kGCTypeProcessWeakCallbacks:
          gc_type = "weakcb";
          break;
        default:
          return;
      }
      AggregateHistogram(gc_hashmap_.get(),
                         value / 1e6,
                         {{"v8js.gc.type", std::string(gc_type)}});
    } break;
  }
}

TSList<EnvList::MetricsStreamHookStor>::iterator
EnvList::AddMetricsStreamHook(uint32_t flags,
                              MetricsStream* stream,
                              MetricsStream::metrics_stream_proxy_sig cb,
                              internal::deleter_sig deleter,
                              void* data) {
  auto it = metrics_stream_hook_list_.push_back(
    { flags, stream, cb, nsolid::internal::user_data(data, deleter) });
  if (metrics_stream_hook_list_.size() == 1)
    UpdateHasMetricsStreamHooks(true);
  return it;
}


void EnvList::RemoveMetricsStreamHook(
    TSList<EnvList::MetricsStreamHookStor>::iterator it) {
  metrics_stream_hook_list_.erase(it);
  if (metrics_stream_hook_list_.size() == 0)
    UpdateHasMetricsStreamHooks(false);
}


void EnvList::update_has_metrics_stream_hooks(SharedEnvInst envinst_sp,
                                              bool has_metrics) {
  DCHECK_EQ(envinst_sp->isolate(), v8::Isolate::TryGetCurrent());

  envinst_sp->has_metrics_stream_hooks_ = has_metrics;
}


void EnvList::UpdateHasMetricsStreamHooks(bool has_metrics) {
  decltype(env_map_) env_map;
  {
    // Copy the envinst map so we don't need to keep it locked the entire time.
    ns_mutex::scoped_lock lock(map_lock_);
    env_map = env_map_;
  }

  for (auto& entry : env_map) {
    SharedEnvInst envinst_sp = entry.second;
    EnvInst::Scope lock(envinst_sp);
    if (!lock.Success())
      continue;

    int er = RunCommand(envinst_sp,
                        CommandType::InterruptOnly,
                        update_has_metrics_stream_hooks,
                        has_metrics);
    if (er) {
      // Nothing to do here, really.
    }
  }
}


void EnvInst::get_heap_stats_(EnvInst* envinst,
                              ThreadMetrics::MetricsStor* stor) {
  HeapStatistics s;
  HeapCodeStatistics c;

  envinst->isolate()->GetHeapStatistics(&s);

  stor->total_heap_size = s.total_heap_size();
  stor->total_heap_size_executable = s.total_heap_size_executable();
  stor->total_physical_size = s.total_physical_size();
  stor->total_available_size = s.total_available_size();
  stor->used_heap_size = s.used_heap_size();
  stor->heap_size_limit = s.heap_size_limit();
  stor->malloced_memory = s.malloced_memory();
  stor->external_memory = s.external_memory();
  stor->peak_malloced_memory = s.peak_malloced_memory();
  stor->number_of_native_contexts = s.number_of_native_contexts();
  stor->number_of_detached_contexts = s.number_of_detached_contexts();
}

void harvestHistogram(UniqueAttributesHashMap& hashmap,
                      SharedPointDataAttributes& points) {
  auto new_points = std::make_shared<PointDataAttributesVector>();
  hashmap->GetAllEntries(
      [&new_points](const MetricAttributes& attrs, Aggregation& agg) -> bool {
        auto point = agg.ToPoint();
        auto* hist =
            opentelemetry::nostd::get_if<Base2ExponentialHistogramPointData>(
                &point);
        if (hist) {
          new_points->push_back({attrs, std::move(*hist)});
        }
        return true;
      });
  points = std::move(new_points);
  // Reset for the next interval.
  hashmap = std::make_unique<AttributesHashMap>(kHistogramCardinalityLimit);
}

void calculateHttpDnsPtiles(
    std::vector<double>& bucket,  // NOLINT(runtime/references)
    std::atomic<double>& median,  // NOLINT(runtime/references)
    std::atomic<double>& ptile) {  // NOLINT(runtime/references)
  std::vector<double> vals;
  double med;
  double nn;

  // By moving the bucket we do not need to clear it later on.
  vals = std::move(bucket);

  calculatePtiles(&vals, &med, &nn);

  median = med;
  ptile = nn;
}


void calculatePtiles(std::vector<double>* vals, double* med, double* nn) {
  if (vals->size() == 0) {
    *med = 0;
    *nn = 0;
    return;
  }
  if (vals->size() == 1) {
    *med = vals->at(0);
    *nn = vals->at(0);
    return;
  }

  const auto n_it = vals->begin() + vals->size() * 0.99;
  std::nth_element(vals->begin(), n_it, vals->end());
  *nn = *n_it;

  if (vals->size() % 2 > 0) {
    const auto m_it = vals->begin() + vals->size() / 2;
    std::nth_element(vals->begin(), m_it, vals->end());
    *med = *m_it;
  } else {
    const auto m_it1 = vals->begin() + vals->size() / 2 - 1;
    const auto m_it2 = vals->begin() + vals->size() / 2 - 1;
    std::nth_element(vals->begin(), m_it1 , vals->end());
    std::nth_element(vals->begin(), m_it2 , vals->end());
    *med = ((*m_it1) + (*m_it2)) / 2;
  }
}


void EnvInst::get_gc_stats_(EnvInst* envinst,
                            ThreadMetrics::MetricsStor* stor) {
  uint64_t* gc_fields = envinst->gc_fields;
  stor->gc_count = gc_fields[kGcCount];
  stor->gc_forced_count = gc_fields[kGcForced];
  stor->gc_full_count = gc_fields[kGcFull];
  stor->gc_major_count = gc_fields[kGcMajor];
  stor->gc_dur_us_median = envinst->gc_ring_.percentile(0.5);
  stor->gc_dur_us99_ptile = envinst->gc_ring_.percentile(0.99);
}


void EnvInst::get_http_dns_stats_(EnvInst* envinst,
                                  ThreadMetrics::MetricsStor* stor) {
  double* js_counts = envinst->count_fields;
  stor->dns_count = js_counts[kDnsCount];
  stor->http_client_abort_count = js_counts[kHttpClientAbortCount];
  stor->http_client_count = js_counts[kHttpClientCount];
  stor->http_server_abort_count = js_counts[kHttpServerAbortCount];
  stor->http_server_count = js_counts[kHttpServerCount];

  stor->dns_median = envinst->dns_median_;
  stor->dns99_ptile = envinst->dns99_ptile_;
  stor->http_client_median = envinst->http_client_median_;
  stor->http_client99_ptile = envinst->http_client99_ptile_;
  stor->http_server_median = envinst->http_server_median_;
  stor->http_server99_ptile = envinst->http_server99_ptile_;

  stor->pipe_server_created_count =
    js_counts[kAsyncPipeServerCreatedCount];
  stor->pipe_server_destroyed_count =
    js_counts[kAsyncPipeServerDestroyedCount];
  stor->pipe_socket_created_count =
    js_counts[kAsyncPipeSocketCreatedCount];
  stor->pipe_socket_destroyed_count =
    js_counts[kAsyncPipeSocketDestroyedCount];
  stor->tcp_server_created_count =
    js_counts[kAsyncTcpServerCreatedCount];
  stor->tcp_server_destroyed_count =
    js_counts[kAsyncTcpServerDestroyedCount];
  stor->tcp_client_created_count =
    js_counts[kAsyncTcpSocketCreatedCount];
  stor->tcp_client_destroyed_count =
    js_counts[kAsyncTcpSocketDestroyedCount];
  stor->udp_socket_created_count =
    js_counts[kAsyncUdpSocketCreatedCount];
  stor->udp_socket_destroyed_count =
    js_counts[kAsyncUdpSocketDestroyedCount];
  stor->promise_created_count =
    js_counts[kAsyncPromiseCreatedCount];
  stor->promise_resolved_count =
    js_counts[kAsyncPromiseResolvedCount];
}


void EnvInst::get_event_loop_stats_(EnvInst* envinst,
                                    ThreadMetrics::MetricsStor* stor) {
  uv_metrics_t* metrics = envinst->metrics_info();
  uint64_t loop_idle_time = uv_metrics_idle_time(envinst->event_loop());
  uint64_t loop_diff = stor->current_hrtime_ - stor->prev_call_time_;
  uint64_t idle_diff = loop_idle_time - stor->prev_idle_time_;
  // On some platforms the clocks backing loop_diff and idle_diff can differ by
  // a few hundred nanoseconds when the loop is nearly 100% idle, making
  // idle_diff slightly larger than loop_diff. Clamp to avoid unsigned
  // underflow in proc_diff and bogus utilization values.
  if (idle_diff > loop_diff)
    idle_diff = loop_diff;
  uint64_t proc_diff = loop_diff - idle_diff;
  uint64_t count_diff = metrics->loop_count - stor->loop_iterations;
  uint64_t events_diff = metrics->events - stor->events_processed;
  auto entry_exit = envinst->provider_times();
  uint64_t entry_time = entry_exit.first;
  uint64_t exit_time = entry_exit.second;

  // If both values are 0 then the event loop hasn't been entered yet. If this
  // is the case then use the starting time of the process as the exit_time.
  if (entry_time == 0 && exit_time == 0)
    exit_time = envinst->env()->time_origin();

  // Current, good, event loop metrics
  stor->loop_idle_time = loop_idle_time;
  stor->loop_iterations = metrics->loop_count;
  stor->loop_iter_with_events = envinst->loop_with_events_;
  stor->events_processed = metrics->events;
  stor->events_waiting = metrics->events_waiting;
  stor->provider_delay = envinst->provider_delay_;
  stor->processing_delay = envinst->processing_delay_;
  // This is likely never going to be exactly 0% since collecting these metrics
  // takes time out of the event loop to process.
  stor->loop_utilization = 1.0 * proc_diff / loop_diff;
  stor->res_5s = envinst->res_arr_[0];
  stor->res_1m = envinst->res_arr_[1];
  stor->res_5m = envinst->res_arr_[2];
  stor->res_15m = envinst->res_arr_[3];

  // Metrics for backwards compatibility.
  stor->loop_total_count = metrics->loop_count;
  stor->loop_avg_tasks = count_diff == 0 ? 0 :
    1.0 * events_diff / count_diff;
  stor->loop_estimated_lag =
    (exit_time > 0 && stor->prev_call_time_ > exit_time) ?
    (stor->current_hrtime_ - exit_time) / 1e6 : envinst->rolling_est_lag_;
  stor->loop_idle_percent = (1 - stor->loop_utilization) * 100;

  stor->prev_call_time_ = stor->current_hrtime_;
  stor->prev_idle_time_ = loop_idle_time;
}


static void AgentId(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(
      OneByteString(args.GetIsolate(), EnvList::Inst()->AgentId().c_str()));
}


static void WriteLog(const FunctionCallbackInfo<Value>& args) {
  DCHECK(args[0]->IsString());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsString());
  DCHECK(args[3]->IsString());
  DCHECK(args[4]->IsUint32());
  node::Utf8Value s(args.GetIsolate(), args[0]);
  node::Utf8Value trace_id(args.GetIsolate(), args[2]);
  node::Utf8Value span_id(args.GetIsolate(), args[3]);
  std::string ss = *s;
  uint64_t nanoseconds =
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  EnvList::Inst()->WriteLogLine(GetLocalEnvInst(args.GetIsolate()),
                                {ss,
                                 args[1].As<v8::Uint32>()->Value(),
                                 nanoseconds,
                                 *trace_id,
                                 *span_id,
                                 args[4].As<v8::Uint32>()->Value()});
}


void BindingData::SlowPushClientBucket(
    const FunctionCallbackInfo<Value>& args) {
  DCHECK(args[0]->IsNumber());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsUint32());
  DCHECK(args[3]->IsString());
  DCHECK(args[4]->IsUint32());
  DCHECK(args[5]->IsUint32());
  Utf8Value server_address(args.GetIsolate(), args[3]);
  std::string error_type;
  if (args.Length() > 6 && args[6]->IsString()) {
    Utf8Value error(args.GetIsolate(), args[6]);
    error_type.assign(*error, error.length());
  }
  PushClientBucketImpl(PrincipalRealm::GetBindingData<BindingData>(args),
                       args[0].As<Number>()->Value(),
                       args[1].As<Uint32>()->Value(),
                       args[2].As<Uint32>()->Value(),
                       std::string(*server_address, server_address.length()),
                       args[4].As<Uint32>()->Value(),
                       args[5].As<Uint32>()->Value(),
                       error_type);
}

void BindingData::FastPushClientBucket(
    v8::Local<v8::Object> receiver,
    double val,
    uint32_t method,
    uint32_t status_code,
    const v8::FastOneByteString& server_address,
    uint32_t server_port,
    uint32_t protocol_version) {
  PushClientBucketImpl(FromJSObject<BindingData>(receiver),
                       val,
                       method,
                       status_code,
                       OneByteToUtf8(server_address),
                       server_port,
                       protocol_version,
                       std::string());
}

void BindingData::PushClientBucketImpl(BindingData* data,
                                       double val,
                                       uint32_t method,
                                       uint32_t status_code,
                                       const std::string& server_address,
                                       uint32_t server_port,
                                       uint32_t protocol_version,
                                       const std::string& error_type) {
  MetricsStream::HttpDatapointAttrs attrs{
      static_cast<MetricsStream::HttpMethod>(method),
      static_cast<uint16_t>(status_code),
      server_address,
      static_cast<uint16_t>(server_port),
      MetricsStream::HttpUrlScheme::kOther,
      static_cast<MetricsStream::HttpProtocolVersion>(protocol_version),
      std::string(),
      error_type};
  data->env()->envinst_->PushClientBucket(val, std::move(attrs));
}

void BindingData::SlowPushDnsBucket(
    const FunctionCallbackInfo<Value>& args) {
  DCHECK(args[0]->IsNumber());
  DCHECK(args[1]->IsString());
  DCHECK(args[2]->IsString());
  Utf8Value name(args.GetIsolate(), args[1]);
  Utf8Value error(args.GetIsolate(), args[2]);
  auto* data = PrincipalRealm::GetBindingData<BindingData>(args);
  data->env()->envinst_->PushDnsBucket(
      args[0].As<Number>()->Value(),
      {std::string(*name, name.length()), std::string(*error, error.length())});
}

void BindingData::FastPushDnsBucket(v8::Local<v8::Object> receiver,
                                    double val,
                                    const v8::FastOneByteString& name,
                                    const v8::FastOneByteString& error) {
  auto* data = FromJSObject<BindingData>(receiver);
  data->env()->envinst_->PushDnsBucket(
      val, {OneByteToUtf8(name), OneByteToUtf8(error)});
}

void BindingData::SlowPushServerBucket(
    const FunctionCallbackInfo<Value>& args) {
  DCHECK(args[0]->IsNumber());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsUint32());
  DCHECK(args[3]->IsUint32());
  DCHECK(args[4]->IsUint32());
  Isolate* isolate = args.GetIsolate();
  std::string route;
  if (args[5]->IsString()) {
    Local<String> route_s = args[5].As<String>();
    route = *node::Utf8Value(isolate, route_s);
  }
  std::string error_type;
  if (args.Length() > 6 && args[6]->IsString()) {
    Utf8Value error(isolate, args[6]);
    error_type.assign(*error, error.length());
  }
  PushServerBucketImpl(PrincipalRealm::GetBindingData<BindingData>(args),
                       args[0].As<Number>()->Value(),
                       args[1].As<Uint32>()->Value(),
                       args[2].As<Uint32>()->Value(),
                       args[3].As<Uint32>()->Value(),
                       args[4].As<Uint32>()->Value(),
                       route,
                       error_type);
}

void BindingData::FastPushServerBucket(v8::Local<v8::Object> receiver,
                                       double val,
                                       uint32_t method,
                                       uint32_t status_code,
                                       uint32_t url_scheme,
                                       uint32_t protocol_version,
                                       const FastOneByteString& route) {
  PushServerBucketImpl(FromJSObject<BindingData>(receiver),
                       val,
                       method,
                       status_code,
                       url_scheme,
                       protocol_version,
                       OneByteToUtf8(route),
                       std::string());
}

void BindingData::PushServerBucketImpl(BindingData* data,
                                       double val,
                                       uint32_t method,
                                       uint32_t status_code,
                                       uint32_t url_scheme,
                                       uint32_t protocol_version,
                                       const std::string& route,
                                       const std::string& error_type) {
  MetricsStream::HttpDatapointAttrs attrs{
      static_cast<MetricsStream::HttpMethod>(method),
      static_cast<uint16_t>(status_code),
      "",
      0,
      static_cast<MetricsStream::HttpUrlScheme>(url_scheme),
      static_cast<MetricsStream::HttpProtocolVersion>(protocol_version),
      route,
      error_type};
  data->env()->envinst_->PushServerBucket(val, std::move(attrs));
}

void BindingData::SlowPushSpanDataDouble(
    const FunctionCallbackInfo<Value>& args) {
  DCHECK(args.Length() == 4 || args.Length() == 5);
  DCHECK(args.Length() == 4 || args[4]->IsNumber());
  DCHECK(args[0]->IsUint32());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsUint32());
  DCHECK(args[3]->IsNumber());
  uint64_t span_id =
      (uint64_t{args[0].As<Uint32>()->Value()} << 32) |
      args[1].As<Uint32>()->Value();
  uint32_t type = args[2].As<Uint32>()->Value();
  double val = args[3].As<Number>()->Value();
  double monotonic = args.Length() == 5
                         ? args[4].As<Number>()->Value()
                         : std::numeric_limits<double>::quiet_NaN();
  PushSpanDataDoubleImpl(PrincipalRealm::GetBindingData<BindingData>(args),
                         span_id,
                         type,
                         val,
                         monotonic);
}

void BindingData::FastPushSpanDataDouble(v8::Local<v8::Object> receiver,
                                         uint32_t span_id_high,
                                         uint32_t span_id_low,
                                         uint32_t type,
                                         double val,
                                         double monotonic) {
  TRACK_V8_FAST_API_CALL("nsolid.pushSpanDataDouble");
  const uint64_t span_id =
      (uint64_t{span_id_high} << 32) | span_id_low;
  PushSpanDataDoubleImpl(
      FromJSObject<BindingData>(receiver), span_id, type, val, monotonic);
}

void BindingData::PushSpanDataDoubleImpl(BindingData* data,
                                         uint64_t span_id,
                                         uint32_t type,
                                         double val,
                                         double monotonic) {
  Span::PropType prop_type = static_cast<Span::PropType>(type);
  EnvInst* envinst = data->env()->envinst_.get();
  std::unique_ptr<tracing::SpanPropBase> prop;
  if (prop_type == Span::kSpanStart) {
    prop = Span::createSpanProp(
        prop_type,
        Span::StartTime{.timestamp = val,
                        .monotonic = monotonic,
                        .thread_name = envinst->GetThreadName()});
  } else {
    prop = Span::createSpanProp<double>(prop_type, val);
  }
  EnvList::Inst()->GetTracer()->pushSpanData(
      SpanItem{ span_id, envinst->thread_id(), std::move(prop) });
}

static const uint32_t* SpanStartIds(v8::Local<v8::Value> value) {
  Local<Uint32Array> ids = value.As<Uint32Array>();
  DCHECK_EQ(ids->Length(), 8);
  DCHECK(ids->HasBuffer());  // Callers must pass an off-heap view.
  return reinterpret_cast<const uint32_t*>(
      static_cast<const uint8_t*>(ids->Buffer()->Data()) + ids->ByteOffset());
}

void BindingData::SlowPushSpanStart(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsUint32Array());
  CHECK(args[1]->IsNumber());
  CHECK(args[2]->IsNumber());
  PushSpanStartImpl(FromJSObject<BindingData>(args.This()),
                    SpanStartIds(args[0]),
                    args[1].As<Number>()->Value(),
                    args[2].As<Number>()->Value());
}

void BindingData::FastPushSpanStart(v8::Local<v8::Object> receiver,
                                    v8::Local<v8::Value> ids,
                                    double start,
                                    double monotonic) {
  TRACK_V8_FAST_API_CALL("nsolid.pushSpanStart");
  PushSpanStartImpl(
      FromJSObject<BindingData>(receiver), SpanStartIds(ids), start, monotonic);
}

void BindingData::PushSpanStartImpl(BindingData* data,
                                    const uint32_t* ids,
                                    double start,
                                    double monotonic) {
  const uint64_t span_id = (uint64_t{ids[0]} << 32) | ids[1];
  EnvInst* envinst = data->env()->envinst_.get();
  auto prop = Span::createSpanProp(
      Span::kSpanStart,
      Span::StartTime{.timestamp = start,
                      .monotonic = monotonic,
                      .has_ids = true,
                      .trace_id = {ids[2], ids[3], ids[4], ids[5]},
                      .parent_id = (uint64_t{ids[6]} << 32) | ids[7],
                      .thread_name = envinst->GetThreadName()});
  EnvList::Inst()->GetTracer()->pushSpanData(
      SpanItem{span_id, envinst->thread_id(), std::move(prop)});
}

void BindingData::SlowPushSpanDataUint64(
    const FunctionCallbackInfo<Value>& args) {
  DCHECK_EQ(args.Length(), 4);
  DCHECK(args[0]->IsUint32());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsUint32());
  DCHECK(args[3]->IsNumber());
  uint64_t span_id =
      (uint64_t{args[0].As<Uint32>()->Value()} << 32) |
      args[1].As<Uint32>()->Value();
  uint32_t type = args[2].As<Uint32>()->Value();
  uint64_t val = args[3].As<Number>()->Value();
  PushSpanDataUint64Impl(PrincipalRealm::GetBindingData<BindingData>(args),
                         span_id,
                         type,
                         val);
}


void BindingData::FastPushSpanDataUint64(v8::Local<v8::Object> receiver,
                                         uint32_t span_id_high,
                                         uint32_t span_id_low,
                                         uint32_t type,
                                         uint64_t val) {
  TRACK_V8_FAST_API_CALL("nsolid.pushSpanDataUint64");
  const uint64_t span_id =
      (uint64_t{span_id_high} << 32) | span_id_low;
  PushSpanDataUint64Impl(FromJSObject<BindingData>(receiver),
                         span_id,
                         type,
                         val);
}


void BindingData::PushSpanDataUint64Impl(BindingData* data,
                                         uint64_t span_id,
                                         uint32_t type,
                                         uint64_t val) {
  Span::PropType prop_type = static_cast<Span::PropType>(type);
  auto prop = Span::createSpanProp<uint64_t>(prop_type, val);
  EnvInst* envinst = data->env()->envinst_.get();
  EnvList::Inst()->GetTracer()->pushSpanData(
      SpanItem{ span_id, envinst->thread_id(), std::move(prop) });
}

void BindingData::SlowPushSpanDataString(
    const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  DCHECK_EQ(args.Length(), 4);
  DCHECK(args[0]->IsUint32());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsUint32());
  DCHECK(args[3]->IsString());
  uint64_t span_id =
      (uint64_t{args[0].As<Uint32>()->Value()} << 32) |
      args[1].As<Uint32>()->Value();
  uint32_t type = args[2].As<Uint32>()->Value();
  Local<String> value_s = args[3].As<String>();
  BindingData* data = FromJSObject<BindingData>(args.This());
  const std::string val = *node::Utf8Value(isolate, value_s);
  PushSpanDataStringImpl(data, span_id, type, val);
}


void BindingData::FastPushSpanDataString(v8::Local<v8::Object> receiver,
                                         uint32_t span_id_high,
                                         uint32_t span_id_low,
                                         uint32_t type,
                                         const FastOneByteString& val) {
  const uint64_t span_id =
      (uint64_t{span_id_high} << 32) | span_id_low;
  TRACK_V8_FAST_API_CALL("nsolid.pushSpanDataString");
  PushSpanDataStringImpl(FromJSObject<BindingData>(receiver),
                         span_id,
                         type,
                         OneByteToUtf8(val));
}


void BindingData::PushSpanDataStringImpl(BindingData* data,
                                         uint64_t span_id,
                                         uint32_t type,
                                         const std::string& val) {
  Span::PropType prop_type = static_cast<Span::PropType>(type);
  auto prop = Span::createSpanProp<std::string>(prop_type, val);
  EnvInst* envinst = data->env()->envinst_.get();
  EnvList::Inst()->GetTracer()->pushSpanData(
      SpanItem{ span_id, envinst->thread_id(), std::move(prop) });
}


void BindingData::SlowPushSpanDataString3(
    const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  DCHECK_EQ(args.Length(), 6);
  DCHECK(args[0]->IsUint32());
  DCHECK(args[1]->IsUint32());
  DCHECK(args[2]->IsUint32());
  DCHECK(args[3]->IsString());
  DCHECK(args[4]->IsString());
  DCHECK(args[5]->IsString());
  uint64_t span_id =
      (uint64_t{args[0].As<Uint32>()->Value()} << 32) |
      args[1].As<Uint32>()->Value();
  uint32_t type = args[2].As<Uint32>()->Value();
  Local<String> value_s1 = args[3].As<String>();
  Local<String> value_s2 = args[4].As<String>();
  Local<String> value_s3 = args[5].As<String>();
  BindingData* data = FromJSObject<BindingData>(args.This());
  const std::string val1 = *node::Utf8Value(isolate, value_s1);
  const std::string val2 = *node::Utf8Value(isolate, value_s2);
  const std::string val3 = *node::Utf8Value(isolate, value_s3);
  PushSpanDataStringImpl3(data, span_id, type, val1, val2, val3);
}


void BindingData::FastPushSpanDataString3(v8::Local<v8::Object> receiver,
                                          uint32_t span_id_high,
                                          uint32_t span_id_low,
                                          uint32_t type,
                                          const FastOneByteString& val1,
                                          const FastOneByteString& val2,
                                          const FastOneByteString& val3) {
  const uint64_t span_id =
      (uint64_t{span_id_high} << 32) | span_id_low;
  TRACK_V8_FAST_API_CALL("nsolid.pushSpanDataString3");
  PushSpanDataStringImpl3(FromJSObject<BindingData>(receiver),
                          span_id,
                          type,
                         OneByteToUtf8(val1),
                         OneByteToUtf8(val2),
                         OneByteToUtf8(val3));
}

void BindingData::PushSpanDataStringImpl3(BindingData* data,
                                          uint64_t span_id,
                                          uint32_t type,
                                          const std::string& val1,
                                          const std::string& val2,
                                          const std::string& val3) {
  Span::PropType prop_type = static_cast<Span::PropType>(type);
  ASSERT_EQ(prop_type, Span::kSpanHttpReqUrl);
  auto prop =
      Span::createSpanProp<std::string>(prop_type, val1 + "//" + val2 + val3);
  EnvInst* envinst = data->env()->envinst_.get();
  EnvList::Inst()->GetTracer()->pushSpanData(
      SpanItem{ span_id, envinst->thread_id(), std::move(prop) });
}

static double WallTimeMs() {
  uv_timespec64_t ts;
  CHECK_EQ(0, uv_clock_gettime(UV_CLOCK_REALTIME, &ts));
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

void BindingData::SlowGetWallTime(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(WallTimeMs());
}

double BindingData::FastGetWallTime(v8::Local<v8::Value> receiver) {
  TRACK_V8_FAST_API_CALL("nsolid.getWallTime");
  return WallTimeMs();
}

void BindingData::SlowGetSpanId(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsUint8Array());
  Local<Uint8Array> output = args[0].As<Uint8Array>();
  DCHECK_EQ(output->Length(), 8);
  DCHECK(output->HasBuffer());  // Callers must pass an off-heap view.
  uint8_t* buffer =
      static_cast<uint8_t*>(output->Buffer()->Data()) + output->ByteOffset();
  auto* data = FromJSObject<BindingData>(args.This());
  utils::generate_random_buf(buffer, 8, &data->tracing_id_state_);
}

void BindingData::FastGetSpanId(v8::Local<v8::Object> receiver,
                                v8::Local<v8::Value> buffer) {
  TRACK_V8_FAST_API_CALL("nsolid.getSpanId");
  Local<Uint8Array> output = buffer.As<Uint8Array>();
  DCHECK_EQ(output->Length(), 8);
  DCHECK(output->HasBuffer());  // Callers must pass an off-heap view.
  uint8_t* dst_data =
      static_cast<uint8_t*>(output->Buffer()->Data()) + output->ByteOffset();
  auto* data = FromJSObject<BindingData>(receiver);
  utils::generate_random_buf(dst_data, 8, &data->tracing_id_state_);
}

void BindingData::SlowGetTraceId(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsUint8Array());
  Local<Uint8Array> output = args[0].As<Uint8Array>();
  DCHECK_EQ(output->Length(), 16);
  DCHECK(output->HasBuffer());  // Callers must pass an off-heap view.
  uint8_t* buffer =
      static_cast<uint8_t*>(output->Buffer()->Data()) + output->ByteOffset();
  auto* data = FromJSObject<BindingData>(args.This());
  utils::generate_random_buf(buffer, 16, &data->tracing_id_state_);
}

void BindingData::FastGetTraceId(v8::Local<v8::Object> receiver,
                                 v8::Local<v8::Value> buffer) {
  TRACK_V8_FAST_API_CALL("nsolid.getTraceId");
  Local<Uint8Array> output = buffer.As<Uint8Array>();
  DCHECK_EQ(output->Length(), 16);
  DCHECK(output->HasBuffer());  // Callers must pass an off-heap view.
  uint8_t* dst_data =
      static_cast<uint8_t*>(output->Buffer()->Data()) + output->ByteOffset();
  auto* data = FromJSObject<BindingData>(receiver);
  utils::generate_random_buf(dst_data, 16, &data->tracing_id_state_);
}

static void GetEnvMetrics(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  EnvInst* envinst = EnvInst::GetEnvLocalInst(isolate);
  CHECK_NE(envinst, nullptr);
  ThreadMetrics* tmetrics = &envinst->tmetrics;
  std::string metrics_string;

  int er = tmetrics->Update(isolate);
  if (er)
    return args.GetReturnValue().Set(er);

  args.GetReturnValue().Set(
    String::NewFromUtf8(isolate,
                        tmetrics->toJSON().c_str(),
                        NewStringType::kNormal).ToLocalChecked());
}


static void GetProcessMetrics(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  EnvInst* envinst = EnvInst::GetEnvLocalInst(isolate);
  CHECK_NE(envinst, nullptr);
  ProcessMetrics* pmetrics = &envinst->pmetrics;

  int er = pmetrics->Update();
  if (er)
    return args.GetReturnValue().Set(er);
  args.GetReturnValue().Set(
    String::NewFromUtf8(isolate,
                        pmetrics->toJSON().c_str(),
                        NewStringType::kNormal).ToLocalChecked());
}


static void ClearFatalError(const FunctionCallbackInfo<Value>& args) {
  EnvList::Inst()->ClearSavedExitError();
}


static void SaveFatalError(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsNativeError());
  Isolate* isolate = args.GetIsolate();
  EnvList::Inst()->SetSavedExitError(isolate, args[0]);
}


static void GetProcessInfo(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Local<Value> parsed;
  Local<String> info =
    String::NewFromUtf8(isolate,
                        EnvList::Inst()->GetInfo().c_str(),
                        NewStringType::kNormal).ToLocalChecked();
  if (!JSON::Parse(context, info).ToLocal(&parsed) || !parsed->IsObject()) {
    return args.GetReturnValue().SetNull();
  }

  args.GetReturnValue().Set(parsed);
}


static void StoreProcessInfo(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsString());
  Isolate* isolate = args.GetIsolate();
  Local<String> info_s = args[0].As<String>();
  node::Utf8Value info(isolate, info_s);
  EnvList::Inst()->StoreInfo(std::string(*info));
}


static void UpdateConfig(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();

  CHECK(args[0]->IsString());
  DCHECK(Environment::GetCurrent(isolate)->is_main_thread());

  Local<String> config_s = args[0].As<String>();
  node::Utf8Value config(isolate, config_s);
  EnvList::Inst()->UpdateConfig(std::string(*config));
}


static void close_nsolid_loader(void* ptr) {
  // In case the EnvList command queues are in the middle of processing, prevent
  // the main thread from exiting until all commands have been processed.
  ns_mutex::scoped_lock lock(EnvList::Inst()->command_lock());
}


static void cancel_nsolid_loader(void* ptr) {
  static_cast<ns_timer*>(ptr)->close_and_delete();
}


static void run_nsolid_loader(ns_timer* handle, Environment* env) {
  env->RemoveCleanupHook(cancel_nsolid_loader, handle);

  if (env->can_call_into_js()) {
    HandleScope handle_scope(env->isolate());
    Context::Scope context_scope(env->context());
    InternalCallbackScope callback_scope(
        env, env->process_object(), {0, 0},
        InternalCallbackScope::kSkipAsyncHooks);
    env->nsolid_loader_fn()->Call(
        env->context(), env->process_object(), 0, nullptr).ToLocalChecked();
  }

  handle->close_and_delete();
}


static void RecordStartupTime(const FunctionCallbackInfo<Value>& args) {
  // Since this is a user facing API, don't want to abort if the argument type
  // is incorrect. So instead just return early.
  if (!args[0]->IsString())
    return args.GetReturnValue().Set(-1);
  node::Utf8Value name(args.GetIsolate(), args[0].As<String>());
  EnvInst* envinst = EnvInst::GetEnvLocalInst(args.GetIsolate());
  CHECK_NE(envinst, nullptr);
  envinst->SetStartupTime(*name);
}


static void RunStartInTimeout(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  Environment* env = Environment::GetCurrent(isolate);

  CHECK(env->is_main_thread());
  if (!env->nsolid_loader_fn().IsEmpty()) {
    return;
  }
  CHECK(args[0]->IsFunction());
  CHECK(args[1]->IsUint32());

  node::AtExit(env, close_nsolid_loader, nullptr);
  ns_timer* loader_timer = new ns_timer();
  CHECK_NOT_NULL(loader_timer);
  int er = loader_timer->init(env->event_loop());
  CHECK_EQ(er, 0);

  env->set_nsolid_loader_fn(args[0].As<Function>());
  uint32_t delay = args[1].As<Uint32>()->Value();

  er = loader_timer->start(run_nsolid_loader, delay, 0, env);
  CHECK_EQ(er, 0);
  env->AddCleanupHook(cancel_nsolid_loader, loader_timer);
  loader_timer->unref();
}


static void StoreModuleInfo(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsString());
  CHECK(args[1]->IsString());
  Isolate* isolate = args.GetIsolate();
  Local<String> path_s = args[0].As<String>();
  Local<String> module_s = args[1].As<String>();
  node::Utf8Value path(isolate, path_s);
  node::Utf8Value module(isolate, module_s);
  EnvInst* envinst = EnvInst::GetEnvLocalInst(isolate);
  CHECK_NE(envinst, nullptr);
  envinst->SetModuleInfo(*path, *module);
}


static void GetStartupTimes(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  EnvInst* envinst = EnvInst::GetEnvLocalInst(isolate);
  CHECK_NE(envinst, nullptr);
  std::string ms = envinst->GetStartupTimesJSON();
  Local<String> ms_str =
    String::NewFromUtf8(isolate,
                        ms.c_str(),
                        NewStringType::kNormal).ToLocalChecked();
  args.GetReturnValue().Set(ms_str);
}


static void GetConfig(const FunctionCallbackInfo<Value>& args) {
  EnvList* envlist = EnvList::Inst();
  Isolate* isolate = args.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Local<Value> parsed;
  nlohmann::json config = envlist->current_config();
  Local<String> conf =
    String::NewFromUtf8(isolate,
                        config.dump().c_str(),
                        NewStringType::kNormal).ToLocalChecked();
  if (!JSON::Parse(context, conf).ToLocal(&parsed) || !parsed->IsObject()) {
    return args.GetReturnValue().SetNull();
  }

  args.GetReturnValue().Set(parsed);
}


static void GetConfigVersion(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(EnvList::Inst()->current_config_version());
}

#ifdef __linux__

uint32_t calculateKernelVersion() {
  struct utsname u;
  static uint32_t version = 0;
  uint32_t major;
  uint32_t minor;
  uint32_t patch;
  std::string v_sig;
  char* needle;

  if (version != 0) return version;

  /* Check /proc/version_signature first as it's the way to get the mainline
   * kernel version in Ubuntu. The format is:
   *   Ubuntu ubuntu_kernel_version mainline_kernel_version
   * For example:
   *   Ubuntu 5.15.0-79.86-generic 5.15.111
   */

  if (0 == ReadFileSync(&v_sig, "/proc/version_signature"))
    if (3 ==
        sscanf(v_sig.c_str(), "Ubuntu %*s %u.%u.%u", &major, &minor, &patch))
      goto calculate_version;

  if (-1 == uname(&u)) return 0;

  /* In Debian we need to check `version` instead of `release` to extract the
   * mainline kernel version. This is an example of how it looks like:
   *  #1 SMP Debian 5.10.46-4 (2021-08-03)
   */
  needle = strstr(u.version, "Debian ");
  if (needle != nullptr)
    if (3 == sscanf(needle, "Debian %u.%u.%u", &major, &minor, &patch))
      goto calculate_version;

  if (3 != sscanf(u.release, "%u.%u.%u", &major, &minor, &patch)) return 0;

  /* Handle it when the process runs under the UNAME26 personality:
   *
   * - kernels >= 3.x identify as 2.6.40+x
   * - kernels >= 4.x identify as 2.6.60+x
   *
   * UNAME26 is a poorly conceived hack that doesn't let us distinguish
   * between 4.x kernels and 5.x/6.x kernels so we conservatively assume
   * that 2.6.60+x means 4.x.
   *
   * Fun fact of the day: it's technically possible to observe the actual
   * kernel version for a brief moment because uname() first copies out the
   * real release string before overwriting it with the backcompat string.
   */
  if (major == 2 && minor == 6) {
    if (patch >= 60) {
      major = 4;
      minor = patch - 60;
      patch = 0;
    } else if (patch >= 40) {
      major = 3;
      minor = patch - 40;
      patch = 0;
    }
  }

calculate_version:
  version = major * 65536 + minor * 256 + patch;

  return version;
}
#endif

static void GetKernelVersion(const FunctionCallbackInfo<Value>& args) {
  static uint32_t kernel_version = 0;

#ifdef __linux__
  if (kernel_version != 0) {
    args.GetReturnValue().Set(kernel_version);
    return;
  }

  // Retrieve the kernel version only on Linux
  // as we are going to use it to collect eBPF information
  kernel_version = calculateKernelVersion();
#endif

  args.GetReturnValue().Set(kernel_version);
}

static void PauseMetrics(const FunctionCallbackInfo<Value>& args) {
  EnvInst* envinst = EnvInst::GetEnvLocalInst(args.GetIsolate());
  CHECK_NE(envinst, nullptr);
  if (!envinst->metrics_paused)
    EnvList::Inst()->UpdateConfig(nlohmann::json({{ "pauseMetrics", true }}));
  envinst->metrics_paused = true;
}


static void ResumeMetrics(const FunctionCallbackInfo<Value>& args) {
  EnvInst* envinst = EnvInst::GetEnvLocalInst(args.GetIsolate());
  CHECK_NE(envinst, nullptr);
  if (envinst->metrics_paused)
    EnvList::Inst()->UpdateConfig(nlohmann::json({{ "pauseMetrics", false }}));
  envinst->metrics_paused = false;
}


static void OnCustomCommand(const FunctionCallbackInfo<Value>& args) {
  Environment* env = Environment::GetCurrent(args);
  CHECK(args[0]->IsFunction());
  CHECK(env->nsolid_on_command_fn().IsEmpty());
  env->set_nsolid_on_command_fn(args[0].As<Function>());
}


static void getThreadName(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  args.GetReturnValue().Set(
    String::NewFromUtf8(
        isolate,
        EnvInst::GetEnvLocalInst(isolate)->GetThreadName().c_str(),
        NewStringType::kNormal).ToLocalChecked());
}


static void setThreadName(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsString());
  Isolate* isolate = args.GetIsolate();
  Local<String> name_s = args[0].As<String>();
  node::Utf8Value name(args.GetIsolate(), name_s);
  EnvInst::GetEnvLocalInst(isolate)->SetThreadName(*name);
}


static void SetToggleTracingFn(const FunctionCallbackInfo<Value>& args) {
  Environment* env = Environment::GetCurrent(args);
  CHECK(args[0]->IsFunction());
  CHECK(env->nsolid_toggle_tracing_fn().IsEmpty());
  env->set_nsolid_toggle_tracing_fn(args[0].As<Function>());
}


static void SetTrackPromisesFn(const FunctionCallbackInfo<Value>& args) {
  Environment* env = Environment::GetCurrent(args);
  CHECK(args[0]->IsFunction());
  if (!env->nsolid_track_promises_fn().IsEmpty()) {
    return;
  }
  env->set_nsolid_track_promises_fn(args[0].As<Function>());
}

// Heap profiler records may be released on other threads and may outlive the
// requesting isolate. The requester's cleanup hook keeps the callback alive so
// the Global is always reset on the requesting thread while its isolate exists.
// The reference sent with the final callback is allocated upfront, so the final
// callback, which releases the loop reference, can't be lost to an allocation
// failure.
struct HeapProfileCallback {
  HeapProfileCallback(Environment* env, Local<Function> fn)
      : env(env), fn(env->isolate(), fn) {}

  static std::shared_ptr<HeapProfileCallback> New(Environment* env,
                                                  Local<Function> fn) {
    auto cb = std::make_shared<HeapProfileCallback>(env, fn);
    cb->hook = new std::shared_ptr<HeapProfileCallback>(cb);
    cb->last = new std::shared_ptr<HeapProfileCallback>(cb);
    env->AddCleanupHook(Cleanup, cb->hook);
    // Prevent the loop from exiting until the final callback.
    env->add_refs(1);
    return cb;
  }

  static void Cleanup(void* data) {
    auto* hook = static_cast<std::shared_ptr<HeapProfileCallback>*>(data);
    (*hook)->fn.Reset();
    (*hook)->env->add_refs(-1);
    delete (*hook)->last.exchange(nullptr);
    delete hook;
  }

  void Finish() {
    env->RemoveCleanupHook(Cleanup, hook);
    Cleanup(hook);
  }

  Environment* env;
  v8::Global<Function> fn;
  std::shared_ptr<HeapProfileCallback>* hook;
  std::atomic<std::shared_ptr<HeapProfileCallback>*> last;
  // First dispatch failure, reported with the final callback. Calls for a
  // profile are serialized by the profiler.
  int status = 0;
};

static void heapprofile_js_cb(SharedEnvInst envinst_sp,
                              int status,
                              std::string profile,
                              std::shared_ptr<HeapProfileCallback> cb) {
  // The requester's Environment was already cleaned up.
  if (cb->fn.IsEmpty()) {
    return;
  }

  Environment* env = envinst_sp->env();
  bool last = status != 0 || profile.empty();
  if (!envinst_sp->can_call_into_js()) {
    cb->Finish();
    return;
  }

  Isolate* isolate = envinst_sp->isolate();
  HandleScope handle_scope(isolate);
  Context::Scope context_scope(env->context());

  Local<Value> argv[] = {
    Integer::New(isolate, status),
    last ? Local<Value>::Cast(Null(isolate)) :
           Local<Value>::Cast(
              String::NewFromUtf8(isolate,
                                  profile.c_str(),
                                  NewStringType::kNormal).ToLocalChecked())
  };

  Local<Function> fn = cb->fn.Get(isolate);
  if (last) {
    cb->Finish();
  }
  USE(fn->Call(env->context(), Undefined(isolate), arraysize(argv), argv));
}

static void heapprofile_last_cb(SharedEnvInst envinst_sp, void* data) {
  std::unique_ptr<std::shared_ptr<HeapProfileCallback>> cb(
      static_cast<std::shared_ptr<HeapProfileCallback>*>(data));
  heapprofile_js_cb(envinst_sp, (*cb)->status, std::string(), *cb);
}

static void heapprofile_cb(int status,
                           std::string profile,
                           SharedEnvInst envinst_sp,
                           std::shared_ptr<HeapProfileCallback> cb) {
  if (status == 0 && !profile.empty()) {
    int er = nsolid::RunCommand(envinst_sp,
                                CommandType::EventLoop,
                                heapprofile_js_cb,
                                status,
                                std::move(profile),
                                cb);
    // Only UV_ENOMEM is returned. The other failures mean the requester is
    // gone, so there is nobody to report them to.
    if (er != 0 && cb->status == 0) {
      cb->status = er;
    }
    return;
  }

  if (cb->status == 0) {
    cb->status = status;
  }

  auto* last = cb->last.exchange(nullptr);
  // The callback was already released on the requester thread.
  if (last == nullptr) {
    return;
  }

  int er = EnvInst::RunCommand(
      envinst_sp, heapprofile_last_cb, last, CommandType::EventLoop);
  if (er != 0) {
    delete last;
  }
}

static void HeapProfile(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsNumber());  // thread_id
  CHECK(args[1]->IsNumber());  // duration
  CHECK(args[2]->IsBoolean());  // track_allocations
  CHECK(args[3]->IsBoolean());  // redacted
  CHECK(args[4]->IsFunction());  // stream cb
  uint64_t thread_id = args[0].As<Number>()->Value();
  uint64_t duration = args[1].As<Number>()->Value();
  bool track_allocations = args[2].As<v8::Boolean>()->Value();
  bool redacted = args[3].As<v8::Boolean>()->Value();
  SharedEnvInst envinst = EnvInst::GetInst(thread_id);
  Isolate* isolate = args.GetIsolate();
  auto cb_ptr = HeapProfileCallback::New(Environment::GetCurrent(args),
                                         args[4].As<Function>());

  SharedEnvInst current_envinst = EnvInst::GetCurrent(isolate);
  int ret = Snapshot::StartTrackingHeapObjects(envinst,
                                               redacted,
                                               track_allocations,
                                               duration,
                                               heapprofile_cb,
                                               current_envinst,
                                               cb_ptr);
  if (ret != 0) {
    cb_ptr->Finish();
  }

  args.GetReturnValue().Set(ret);
}

static void HeapProfileEnd(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsNumber());  // thread_id
  uint64_t thread_id = args[0].As<Number>()->Value();
  SharedEnvInst envinst = EnvInst::GetInst(thread_id);
  int ret = Snapshot::StopTrackingHeapObjects(envinst);
  args.GetReturnValue().Set(ret);
}


static void HeapSampling(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsNumber());  // thread_id
  CHECK(args[1]->IsNumber());  // duration
  CHECK(args[2]->IsNumber());  // sample_interval
  CHECK(args[3]->IsUint32());  // stack_depth
  CHECK(args[4]->IsUint32());  // flags
  CHECK(args[5]->IsFunction());  // stream cb
  uint64_t thread_id = args[0].As<Number>()->Value();
  uint64_t duration = args[1].As<Number>()->Value();
  uint64_t sample_interval = args[2].As<Number>()->Value();
  int stack_depth = args[3].As<Uint32>()->Value();
  v8::HeapProfiler::SamplingFlags flags =
    static_cast<v8::HeapProfiler::SamplingFlags>(args[4].As<Uint32>()->Value());
  SharedEnvInst envinst = EnvInst::GetInst(thread_id);
  Isolate* isolate = args.GetIsolate();
  auto cb_ptr = HeapProfileCallback::New(Environment::GetCurrent(args),
                                         args[5].As<Function>());

  SharedEnvInst current_envinst = EnvInst::GetCurrent(isolate);
  int ret = Snapshot::StartSampling(envinst,
                                    sample_interval,
                                    stack_depth,
                                    flags,
                                    duration,
                                    heapprofile_cb,
                                    current_envinst,
                                    cb_ptr);
  if (ret != 0) {
    cb_ptr->Finish();
  }

  args.GetReturnValue().Set(ret);
}


static void HeapSamplingEnd(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsNumber());  // thread_id
  uint64_t thread_id = args[0].As<Number>()->Value();
  SharedEnvInst envinst = EnvInst::GetInst(thread_id);
  int ret = Snapshot::StopSampling(envinst);
  args.GetReturnValue().Set(ret);
}


static void CustomCommandResponse(const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsString());
  CHECK(args[1]->IsString());
  CHECK(args[2]->IsBoolean());
  Isolate* isolate = args.GetIsolate();
  EnvInst* envinst = EnvInst::GetEnvLocalInst(isolate);
  Local<String> req_id_s = args[0].As<String>();
  node::Utf8Value req_id(isolate, req_id_s);
  Local<String> value_s = args[1].As<String>();
  node::Utf8Value value(isolate, value_s);
  args.GetReturnValue().Set(
      envinst->CustomCommandResponse(*req_id, *value, args[2]->IsTrue()));
}


static void AttachRequestToCustomCommand(
    const FunctionCallbackInfo<Value>& args) {
  CHECK(args[0]->IsObject());
  CHECK(args[1]->IsString());
  Isolate* isolate = args.GetIsolate();
  Local<String> req_id_s = args[1].As<String>();
  node::Utf8Value req_id(isolate, req_id_s);
  auto* req = new (std::nothrow) EnvInst::CustomCommandGlobalReq({
    *req_id,
    { isolate, args[0].As<Object>() }
  });

  if (req == nullptr) {
    args.GetReturnValue().Set(UV_ENOMEM);
    return;
  }

  req->request.SetWeak(req,
                       EnvInst::CustomCommandReqWeakCallback,
                       WeakCallbackType::kParameter);

  args.GetReturnValue().Set(0);
}


static void GetOnBlockedBody(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  auto body = EnvInst::GetEnvLocalInst(isolate)->GetOnBlockedBody();
  CHECK(!body.empty());
  args.GetReturnValue().Set(
    String::NewFromUtf8(isolate,
                        body.c_str(),
                        v8::NewStringType::kNormal).ToLocalChecked());
}


static void SetupArrayBufferExports(Isolate* isolate,
                                    Local<Object> target,
                                    Local<Context> context,
                                    SharedEnvInst envinst_sp) {
  std::unique_ptr<BackingStore> bs =
    ArrayBuffer::NewBackingStore(envinst_sp->count_fields,
                                 EnvInst::kFieldCount * sizeof(double),
                                 [](void*, size_t, void*){},
                                 nullptr);

  Local<ArrayBuffer> ab = ArrayBuffer::New(isolate, std::move(bs));
  target->Set(context,
              OneByteString(isolate, "nsolid_counts"),
              Float64Array::New(ab, 0, EnvInst::kFieldCount)).Check();

  uint32_t* tf = envinst_sp->get_trace_flags();
  std::unique_ptr<BackingStore> trace_flags_bs =
    ArrayBuffer::NewBackingStore(tf,
                                 sizeof(uint32_t),
                                 [](void*, size_t, void*){},
                                 nullptr);

  Local<ArrayBuffer> trace_flags_ab =
    ArrayBuffer::New(isolate, std::move(trace_flags_bs));
  target->Set(context,
              OneByteString(isolate, "trace_flags"),
              Uint32Array::New(trace_flags_ab, 0, 1)).Check();

  double* tsr = envinst_sp->trace_sample_rate();
  std::unique_ptr<BackingStore> trace_sample_rate_bs =
    ArrayBuffer::NewBackingStore(tsr,
                                 sizeof(double),
                                 [](void*, size_t, void*){},
                                 nullptr);

  Local<ArrayBuffer> trace_sample_rate_ab =
    ArrayBuffer::New(isolate, std::move(trace_sample_rate_bs));
  target->Set(context,
              OneByteString(isolate, "trace_sample_rate"),
              Float64Array::New(trace_sample_rate_ab, 0, 1)).Check();
}


static void SetupArrayBuffers(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  SetupArrayBufferExports(isolate,
                          args.This(),
                          isolate->GetCurrentContext(),
                          EnvInst::GetCurrent(isolate));
}


BindingData::BindingData(Realm* realm, Local<Object> object)
    : SnapshotableObject(realm, object, type_int) {
}


bool BindingData::PrepareForSerialization(Local<Context> context,
                                          v8::SnapshotCreator* creator) {
  // Return true because we need to maintain the reference to the binding from
  // JS land.
  return true;
}


InternalFieldInfoBase* BindingData::Serialize(int index) {
  DCHECK_IS_SNAPSHOT_SLOT(index);
  InternalFieldInfo* info =
      InternalFieldInfoBase::New<InternalFieldInfo>(type());
  return info;
}


void BindingData::Deserialize(Local<Context> context,
                              Local<Object> holder,
                              int index,
                              InternalFieldInfoBase* info) {
  DCHECK_IS_SNAPSHOT_SLOT(index);
  HandleScope scope(Isolate::GetCurrent());
  Realm* realm = Realm::GetCurrent(context);
  BindingData* binding = realm->AddBindingData<BindingData>(holder);
  CHECK_NOT_NULL(binding);
}

v8::CFunction BindingData::fast_push_client_bucket_(
    v8::CFunction::Make(FastPushClientBucket));
v8::CFunction BindingData::fast_push_dns_bucket_(
    v8::CFunction::Make(FastPushDnsBucket));
v8::CFunction BindingData::fast_push_server_bucket_(
    v8::CFunction::Make(FastPushServerBucket));
v8::CFunction BindingData::fast_push_span_data_double_(
    v8::CFunction::Make(FastPushSpanDataDouble));
v8::CFunction BindingData::fast_push_span_start_(
    v8::CFunction::Make(FastPushSpanStart));
v8::CFunction BindingData::fast_push_span_data_uint64_(
    v8::CFunction::Make(FastPushSpanDataUint64));
v8::CFunction BindingData::fast_push_span_data_string_(
    v8::CFunction::Make(FastPushSpanDataString));
v8::CFunction BindingData::fast_push_span_data_string3_(
    v8::CFunction::Make(FastPushSpanDataString3));
v8::CFunction BindingData::fast_get_span_id_(
    v8::CFunction::Make(FastGetSpanId));
v8::CFunction BindingData::fast_get_trace_id_(
    v8::CFunction::Make(FastGetTraceId));
v8::CFunction BindingData::fast_get_wall_time_(
    v8::CFunction::Make(FastGetWallTime));

void BindingData::Initialize(Local<Object> target,
                             Local<Value> unused,
                             Local<Context> context,
                             void* priv) {
  Environment* env = Environment::GetCurrent(context);
  auto envinst_sp = EnvInst::GetCurrent(context);
  Isolate* isolate = env->isolate();
  Realm* realm = Realm::GetCurrent(context);
  BindingData* const binding_data =
      realm->AddBindingData<BindingData>(target);
  if (binding_data == nullptr) return;

  SetFastMethod(context,
                target,
                "pushClientBucket",
                SlowPushClientBucket,
                &fast_push_client_bucket_);
  SetFastMethod(context,
                target,
                "pushDnsBucket",
                SlowPushDnsBucket,
                &fast_push_dns_bucket_);
  SetFastMethod(context,
                target,
                "pushServerBucket",
                SlowPushServerBucket,
                &fast_push_server_bucket_);
  SetFastMethod(context,
                target,
                "pushSpanDataDouble",
                SlowPushSpanDataDouble,
                &fast_push_span_data_double_);
  SetFastMethod(context,
                target,
                "pushSpanStart",
                SlowPushSpanStart,
                &fast_push_span_start_);
  SetFastMethod(context,
                target,
                "pushSpanDataUint64",
                SlowPushSpanDataUint64,
                &fast_push_span_data_uint64_);
  SetFastMethod(context,
                target,
                "pushSpanDataString",
                SlowPushSpanDataString,
                &fast_push_span_data_string_);
  SetFastMethod(context,
                target,
                "pushSpanDataString3",
                SlowPushSpanDataString3,
                &fast_push_span_data_string3_);
  SetFastMethod(context,
                target,
                "getSpanId",
                SlowGetSpanId,
                &fast_get_span_id_);
  SetFastMethod(context,
                target,
                "getTraceId",
                SlowGetTraceId,
                &fast_get_trace_id_);
  SetFastMethodNoSideEffect(
      context, target, "getWallTime", SlowGetWallTime, &fast_get_wall_time_);

  SetMethod(context, target, "agentId", AgentId);
  SetMethod(context, target, "writeLog", WriteLog);
  SetMethod(context,
            target,
            "failAbortWatchdogForTesting",
            FailAbortWatchdogForTesting);
  SetMethod(context, target, "getEnvMetrics", GetEnvMetrics);
  SetMethod(context, target, "getProcessMetrics", GetProcessMetrics);
  SetMethod(context, target, "getProcessInfo", GetProcessInfo);
  SetMethod(context, target, "storeProcessInfo", StoreProcessInfo);
  SetMethod(context, target, "saveFatalError", SaveFatalError);
  SetMethod(context, target, "clearFatalError", ClearFatalError);
  SetMethod(context, target, "updateConfig", UpdateConfig);
  SetMethod(context, target, "recordStartupTime", RecordStartupTime);
  SetMethod(context, target, "runStartInTimeout", RunStartInTimeout);
  SetMethod(context, target, "storeModuleInfo", StoreModuleInfo);
  SetMethod(context, target, "getStartupTimes", GetStartupTimes);
  SetMethod(context, target, "getConfig", GetConfig);
  SetMethod(context, target, "getConfigVersion", GetConfigVersion);
  SetMethod(context, target, "getKernelVersion", GetKernelVersion);
  SetMethod(context, target, "pauseMetrics", PauseMetrics);
  SetMethod(context, target, "resumeMetrics", ResumeMetrics);
  SetMethod(context, target, "onCustomCommand", OnCustomCommand);
  SetMethod(context, target, "customCommandResponse", CustomCommandResponse);
  SetMethod(context,
            target,
            "attachRequestToCustomCommand",
            AttachRequestToCustomCommand);
  SetMethod(context, target, "getThreadName", getThreadName);
  SetMethod(context, target, "setThreadName", setThreadName);
  SetMethod(context, target, "setToggleTracingFn", SetToggleTracingFn);
  SetMethod(context, target, "setTrackPromisesFn", SetTrackPromisesFn);
  SetMethod(context, target, "heapProfile", HeapProfile);
  SetMethod(context, target, "heapProfileEnd", HeapProfileEnd);
  SetMethod(context, target, "heapSampling", HeapSampling);
  SetMethod(context, target, "heapSamplingEnd", HeapSamplingEnd);

  SetMethod(context, target, "_getOnBlockedBody", GetOnBlockedBody);
  SetMethod(context, target, "_setupArrayBuffers", SetupArrayBuffers);

  Local<Object> consts_enum = Object::New(isolate);

#define V(Name)                                                                \
  consts_enum->Set(context,                                                    \
                   OneByteString(isolate, #Name),                              \
                   Integer::New(isolate, EnvInst::Name)).Check();
  NSOLID_JS_METRICS_COUNTERS(V)
#undef V

#define V(Name, Val, Str)                                                      \
  consts_enum->Set(context,                                                    \
                   OneByteString(isolate, #Name),                              \
                   Integer::New(isolate, Tracer::Name)).Check();
  NSOLID_SPAN_TYPES(V)
#undef V

#define V(Name)                                                                \
  consts_enum->Set(context,                                                    \
                   OneByteString(isolate, #Name),                              \
                   Integer::New(isolate, Tracer::Name)).Check();
  NSOLID_SPAN_END_REASONS(V)
#undef V

#define V(Name)                                                                \
  consts_enum->Set(context,                                                    \
                   OneByteString(isolate, #Name),                              \
                   Integer::New(isolate, Span::Name)).Check();
  NSOLID_SPAN_DNS_TYPES(V)
  NSOLID_SPAN_PROP_TYPES_STRINGS(V)
  NSOLID_SPAN_PROP_TYPES_NUMBERS(V)
#undef V

#define V(Enum, Type, CName, JSName)                                           \
  consts_enum->Set(context,                                                    \
                   OneByteString(isolate, #Enum),                              \
                   Integer::New(isolate, Span::Enum)).Check();
  NSOLID_SPAN_ATTRS(V)
#undef V

#define NSOLID_EXPORT_CONST(Name, ValueExpr)                                   \
  consts_enum                                                                  \
      ->Set(context,                                                           \
            OneByteString(isolate, #Name),                                     \
            Integer::New(isolate, static_cast<int>(ValueExpr)))                \
      .Check();

#define NSOLID_HTTP_METHOD_CONSTS(V)                                           \
  V(kHttpMethodGet, MetricsStream::HttpMethod::kGet)                           \
  V(kHttpMethodHead, MetricsStream::HttpMethod::kHead)                         \
  V(kHttpMethodPost, MetricsStream::HttpMethod::kPost)                         \
  V(kHttpMethodPut, MetricsStream::HttpMethod::kPut)                           \
  V(kHttpMethodDelete, MetricsStream::HttpMethod::kDelete)                     \
  V(kHttpMethodConnect, MetricsStream::HttpMethod::kConnect)                   \
  V(kHttpMethodOptions, MetricsStream::HttpMethod::kOptions)                   \
  V(kHttpMethodTrace, MetricsStream::HttpMethod::kTrace)                       \
  V(kHttpMethodPatch, MetricsStream::HttpMethod::kPatch)                       \
  V(kHttpMethodOther, MetricsStream::HttpMethod::kOther)

#define NSOLID_HTTP_VERSION_CONSTS(V)                                          \
  V(kHttpVersion10, MetricsStream::HttpProtocolVersion::k10)                   \
  V(kHttpVersion11, MetricsStream::HttpProtocolVersion::k11)                   \
  V(kHttpVersion2, MetricsStream::HttpProtocolVersion::k2)                     \
  V(kHttpVersionOther, MetricsStream::HttpProtocolVersion::kOther)

#define NSOLID_HTTP_SCHEME_CONSTS(V)                                           \
  V(kHttpSchemeHttp, MetricsStream::HttpUrlScheme::kHttp)                      \
  V(kHttpSchemeHttps, MetricsStream::HttpUrlScheme::kHttps)                    \
  V(kHttpSchemeOther, MetricsStream::HttpUrlScheme::kOther)

  NSOLID_HTTP_METHOD_CONSTS(NSOLID_EXPORT_CONST)
  NSOLID_HTTP_VERSION_CONSTS(NSOLID_EXPORT_CONST)
  NSOLID_HTTP_SCHEME_CONSTS(NSOLID_EXPORT_CONST)

#undef NSOLID_HTTP_SCHEME_CONSTS
#undef NSOLID_HTTP_VERSION_CONSTS
#undef NSOLID_HTTP_METHOD_CONSTS
#undef NSOLID_EXPORT_CONST

  consts_enum->Set(context,
                   OneByteString(isolate, "kTraceFieldCount"),
                   Integer::New(isolate, EnvInst::kFieldCount)).Check();
  target->Set(context,
              OneByteString(isolate, "nsolid_consts"),
              consts_enum).Check();

  /*
   * Don't setup the ArrayBuffers (nsolid_counts, trace_flags) in the main
   * thread yet as it's part of the snapshot now, so at this point there's no
   * real backing memory. It'll be setup later on, on initialization @
   * nsolid_loader.
   */
  if (!env->is_main_thread()) {
    SetupArrayBufferExports(isolate, target, context, envinst_sp);
  }

  target->Set(
      context,
      OneByteString(isolate, "nsolid_tracer_s"),
      Symbol::New(
        isolate, OneByteString(isolate, "nsolid_timer_tracer"))).Check();

  target->Set(
      context,
      OneByteString(isolate, "nsolid_span_id_s"),
      Symbol::New(
        isolate, OneByteString(isolate, "nsolid_span_id"))).Check();

  target
      ->Set(context,
            OneByteString(isolate, "nsolid_route_s"),
            Symbol::New(isolate, OneByteString(isolate, "nsolid_route")))
      .Check();

  target
      ->Set(context,
            OneByteString(isolate, "nsolid_net_prot_s"),
            Symbol::New(isolate, OneByteString(isolate, "nsolid_net_prot")))
      .Check();
}


void BindingData::RegisterExternalReferences(
    ExternalReferenceRegistry* registry) {

  registry->Register(SlowPushClientBucket);
  registry->Register(fast_push_client_bucket_);

  registry->Register(SlowPushDnsBucket);
  registry->Register(fast_push_dns_bucket_);

  registry->Register(SlowPushServerBucket);
  registry->Register(fast_push_server_bucket_);

  registry->Register(SlowPushSpanDataDouble);
  registry->Register(fast_push_span_data_double_);

  registry->Register(SlowPushSpanStart);
  registry->Register(fast_push_span_start_);

  registry->Register(SlowPushSpanDataUint64);
  registry->Register(fast_push_span_data_uint64_);

  registry->Register(SlowPushSpanDataString);
  registry->Register(fast_push_span_data_string_);

  registry->Register(SlowPushSpanDataString3);
  registry->Register(fast_push_span_data_string3_);

  registry->Register(SlowGetSpanId);
  registry->Register(fast_get_span_id_);

  registry->Register(SlowGetTraceId);
  registry->Register(fast_get_trace_id_);

  registry->Register(SlowGetWallTime);
  registry->Register(fast_get_wall_time_);

  registry->Register(AgentId);
  registry->Register(WriteLog);
  registry->Register(FailAbortWatchdogForTesting);
  registry->Register(GetEnvMetrics);
  registry->Register(GetProcessMetrics);
  registry->Register(GetProcessInfo);
  registry->Register(StoreProcessInfo);
  registry->Register(SaveFatalError);
  registry->Register(ClearFatalError);
  registry->Register(UpdateConfig);
  registry->Register(RecordStartupTime);
  registry->Register(RunStartInTimeout);
  registry->Register(StoreModuleInfo);
  registry->Register(GetStartupTimes);
  registry->Register(GetConfig);
  registry->Register(GetConfigVersion);
  registry->Register(GetKernelVersion);
  registry->Register(PauseMetrics);
  registry->Register(ResumeMetrics);
  registry->Register(OnCustomCommand);
  registry->Register(CustomCommandResponse);
  registry->Register(AttachRequestToCustomCommand);
  registry->Register(getThreadName);
  registry->Register(setThreadName);
  registry->Register(SetToggleTracingFn);
  registry->Register(SetTrackPromisesFn);
  registry->Register(HeapProfile);
  registry->Register(HeapProfileEnd);
  registry->Register(HeapSampling);
  registry->Register(HeapSamplingEnd);
  registry->Register(GetOnBlockedBody);
  registry->Register(SetupArrayBuffers);
}

}  // namespace nsolid
}  // namespace node

NODE_BINDING_CONTEXT_AWARE_INTERNAL(nsolid_api,
                                    node::nsolid::BindingData::Initialize)
NODE_BINDING_EXTERNAL_REFERENCE(
    nsolid_api, node::nsolid::BindingData::RegisterExternalReferences)
