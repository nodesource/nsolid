#include <assert.h>
#include <node.h>
#include <nsolid/nsolid_api.h>
#include <atomic>

using node::nsolid::EnvList;
using node::nsolid::MetricsStream;
using node::nsolid::Tracer;

static uv_async_t hold_async;
static uv_sem_t ready;
static std::atomic<bool> release_thread{false};
static std::atomic<bool> start_dispatch{false};
static std::atomic<unsigned> spans{0};
static std::atomic<unsigned> metrics{0};
static bool timeout_test;
static bool inflight_test;
static unsigned expected_items;

static void Hold(uv_async_t* handle) {
  if (!inflight_test) {
    // Only the dedicated exit flush can deliver the pending batches.
    uv_walk(
        handle->loop,
        +[](uv_handle_t* h, void*) {
          if (h->type == UV_TIMER)
            uv_timer_stop(reinterpret_cast<uv_timer_t*>(h));
        },
        nullptr);
  }
  uv_sem_post(&ready);
  while (inflight_test  ? !start_dispatch
         : timeout_test ? !release_thread
                        : !EnvList::Inst()->exiting()) {
    uv_sleep(1);
  }
  // Keep the queues pending until DoExit has begun waiting for its flush.
  if (!timeout_test) uv_sleep(10);
  uv_close(reinterpret_cast<uv_handle_t*>(handle), nullptr);
}

static void AtExit(bool on_signal, bool) {
  assert(!on_signal);
  assert(spans == (timeout_test || inflight_test ? 0u : expected_items));
  assert(metrics == (timeout_test ? 0u : expected_items));
  release_thread = true;
}

static void Prepare(const v8::FunctionCallbackInfo<v8::Value>& args) {
  timeout_test = args[0]->IsTrue();
  inflight_test = args[1]->IsTrue();
  expected_items =
      args[2]->Uint32Value(args.GetIsolate()->GetCurrentContext()).FromJust();
  int er = uv_sem_init(&ready, 0);
  assert(er == 0);
  Tracer::CreateInstance(
      Tracer::kSpanCustom, +[](Tracer*, const Tracer::SpanStor&) {
        assert(node::nsolid::utils::are_threads_equal(
            uv_thread_self(), EnvList::Inst()->thread()));
        ++spans;
      });
  MetricsStream::CreateInstance(
      static_cast<uint32_t>(MetricsStream::Type::kDns),
      +[](MetricsStream*, const MetricsStream::metrics_stream_bucket& bucket) {
        if (bucket.empty()) return;
        assert(node::nsolid::utils::are_threads_equal(
            uv_thread_self(), EnvList::Inst()->thread()));
        if (inflight_test) {
          uv_sem_post(&ready);
          while (!EnvList::Inst()->exiting()) uv_sleep(1);
          uv_sleep(10);
        }
        metrics += bucket.size();
      });
  EnvList* envlist = EnvList::Inst();
  er = node::nsolid::AtExitHook(AtExit);
  assert(er == 0);
  er = envlist->QueueCallback(
      +[](void*) {
        int er =
            uv_async_init(EnvList::Inst()->thread_loop(), &hold_async, Hold);
        assert(er == 0);
        uv_sem_post(&ready);
      },
      nullptr);
  assert(er == 0);
  uv_sem_wait(&ready);
  er = uv_async_send(&hold_async);
  assert(er == 0);
  uv_sem_wait(&ready);
}

static void WaitForBatch(const v8::FunctionCallbackInfo<v8::Value>&) {
  start_dispatch = true;
  uv_sem_wait(&ready);
}

static void QueueCommand(const v8::FunctionCallbackInfo<v8::Value>&) {
  int er = EnvList::Inst()->QueueCallback(
      +[](void*) {}, nullptr);
  assert(er == 0);
}

NODE_MODULE_INIT(/* exports, module, context */) {
  NODE_SET_METHOD(exports, "prepare", Prepare);
  NODE_SET_METHOD(exports, "waitForBatch", WaitForBatch);
  NODE_SET_METHOD(exports, "queueCommand", QueueCommand);
}
