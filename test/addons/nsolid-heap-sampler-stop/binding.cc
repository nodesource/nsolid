#include <node.h>
#include <nsolid.h>
#include <uv.h>
#include <v8-profiler.h>
#include <v8.h>

#include <assert.h>
#include <atomic>
#include <string>

using node::nsolid::CommandType;
using node::nsolid::SharedEnvInst;
using node::nsolid::Snapshot;
using v8::Array;
using v8::FunctionCallbackInfo;
using v8::HandleScope;
using v8::Integer;
using v8::Isolate;
using v8::Local;
using v8::Value;

// Interrupt commands run in the order they were queued, and those queued from
// the JS thread can't run until the current one (or the binding call) returns.
// The scenarios queue their own commands between the ones of the heap sampler
// to run them in a known order.

constexpr uint64_t kShortDuration = 1;
constexpr uint64_t kAfterShortDuration = 50;
constexpr uint64_t kLongDuration = 60 * 60 * 1000;
constexpr int kMaxSamplings = 2;

struct Sampling {
  std::atomic<int> profiles;
  std::atomic<int> successes;
  std::atomic<int> failures;
};

static Sampling samplings[kMaxSamplings];
static std::atomic<bool> finished;
static bool v8_sampling;
static uv_sem_t sem;

static void sampled_cb(int status, std::string profile, int id) {
  Sampling& sampling = samplings[id];
  if (!profile.empty()) {
    sampling.profiles++;
  } else if (status == 0) {
    sampling.successes++;
  } else {
    sampling.failures++;
  }
}

static void post_sem() {
  uv_sem_post(&sem);
}

// Block the JS thread until the timer of a sampling that was started with
// kShortDuration has fired in the N|Solid thread.
static void wait_for_timer() {
  assert(0 == node::nsolid::QueueCallback(kAfterShortDuration, post_sem));
  uv_sem_wait(&sem);
}

// Block the JS thread until the N|Solid thread has run the queued callbacks.
static void wait_for_callbacks() {
  assert(0 == node::nsolid::QueueCallback(post_sem));
  uv_sem_wait(&sem);
}

static void interrupt(SharedEnvInst envinst, void (*cb)(SharedEnvInst)) {
  assert(0 == node::nsolid::RunCommand(envinst, CommandType::Interrupt, cb));
}

static void start(SharedEnvInst envinst, uint64_t duration, int id) {
  assert(0 == Snapshot::StartSampling(envinst, duration, sampled_cb, id));
}

static void finish(SharedEnvInst) {
  wait_for_callbacks();
  Isolate* isolate = Isolate::GetCurrent();
  HandleScope scope(isolate);
  v8::AllocationProfile* profile =
      isolate->GetHeapProfiler()->GetAllocationProfile();
  v8_sampling = profile != nullptr;
  delete profile;
  finished = true;
}

static void queue_finish(SharedEnvInst envinst) {
  interrupt(envinst, finish);
}

static SharedEnvInst setup(const FunctionCallbackInfo<Value>& args) {
  for (Sampling& sampling : samplings) {
    sampling.profiles = 0;
    sampling.successes = 0;
    sampling.failures = 0;
  }
  finished = false;
  return node::nsolid::GetLocalEnvInst(args.GetIsolate());
}

// The timer fires and queues its interrupt, but the sampling is stopped before
// the interrupt runs.
static void StopSyncAfterTimer(const FunctionCallbackInfo<Value>& args) {
  SharedEnvInst envinst = setup(args);
  start(envinst, kShortDuration, 0);
  interrupt(envinst, [](SharedEnvInst envinst) {
    wait_for_timer();
    assert(0 == Snapshot::StopSamplingSync(envinst));
    interrupt(envinst, finish);
  });
}

// As StopSyncAfterTimer, but the interrupt finds a newer sampling.
static void RestartAfterTimer(const FunctionCallbackInfo<Value>& args) {
  SharedEnvInst envinst = setup(args);
  start(envinst, kShortDuration, 0);
  interrupt(envinst, [](SharedEnvInst envinst) {
    wait_for_timer();
    assert(0 == Snapshot::StopSamplingSync(envinst));
    start(envinst, kShortDuration, 1);
    interrupt(envinst, [](SharedEnvInst envinst) {
      wait_for_timer();
      interrupt(envinst, finish);
    });
  });
}

// The sampling is stopped before the interrupt that starts it runs.
static void StopSyncBeforeStart(const FunctionCallbackInfo<Value>& args) {
  SharedEnvInst envinst = setup(args);
  start(envinst, kLongDuration, 0);
  assert(0 == Snapshot::StopSamplingSync(envinst));
  interrupt(envinst, finish);
}

// Two stops queue an interrupt each to take the profile, and the sampling
// completes in the N|Solid thread between them.
static void StopTwice(const FunctionCallbackInfo<Value>& args) {
  SharedEnvInst envinst = setup(args);
  start(envinst, kLongDuration, 0);
  assert(0 == Snapshot::StopSampling(envinst));
  interrupt(envinst, [](SharedEnvInst envinst) {
    interrupt(envinst, [](SharedEnvInst) { wait_for_callbacks(); });
  });
  assert(0 == Snapshot::StopSampling(envinst));
  interrupt(envinst, queue_finish);
}

static void IsFinished(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(finished.load());
}

static void IsV8Sampling(const FunctionCallbackInfo<Value>& args) {
  args.GetReturnValue().Set(v8_sampling);
}

// Returns [profiles, successes, failures] for the sampling.
static void GetCallbacks(const FunctionCallbackInfo<Value>& args) {
  Isolate* isolate = args.GetIsolate();
  assert(args[0]->IsUint32());
  uint32_t id = args[0].As<v8::Uint32>()->Value();
  assert(id < kMaxSamplings);
  const Sampling& sampling = samplings[id];
  Local<Value> values[] = {
      Integer::New(isolate, sampling.profiles),
      Integer::New(isolate, sampling.successes),
      Integer::New(isolate, sampling.failures),
  };
  args.GetReturnValue().Set(Array::New(isolate, values, 3));
}

NODE_MODULE_INIT(/* exports, module, context */) {
  assert(0 == uv_sem_init(&sem, 0));
  NODE_SET_METHOD(exports, "stopSyncAfterTimer", StopSyncAfterTimer);
  NODE_SET_METHOD(exports, "restartAfterTimer", RestartAfterTimer);
  NODE_SET_METHOD(exports, "stopSyncBeforeStart", StopSyncBeforeStart);
  NODE_SET_METHOD(exports, "stopTwice", StopTwice);
  NODE_SET_METHOD(exports, "isFinished", IsFinished);
  NODE_SET_METHOD(exports, "isV8Sampling", IsV8Sampling);
  NODE_SET_METHOD(exports, "getCallbacks", GetCallbacks);
}
