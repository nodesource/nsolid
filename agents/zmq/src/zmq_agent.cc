#include <openssl/sha.h>
// NOLINTNEXTLINE(build/c++11)
#include <thread>
#include <utility>

#include "zmq_agent.h"
#include "debug_utils-inl.h"
#include "node_internals.h"
#include "zmq_endpoint.h"
#include "zmq_errors.h"
#include "nsolid/nsolid_heap_snapshot.h"
#include "../../src/span_collector.h"


namespace node {
namespace nsolid {

static std::atomic<bool> defer_profile_registration_for_testing = false;

using std::chrono::system_clock;
using std::chrono::time_point;
using nlohmann::json;
using string_vector = std::vector<std::string>;
using ZmqCommandHandleRes = std::pair<ZmqCommandHandle*, int>;
using ZmqDataHandleRes = std::pair<ZmqDataHandle*, int>;
using ZmqBulkHandleRes = std::pair<ZmqBulkHandle*, int>;

template <typename... Args>
inline void Debug(Args&&... args) {
  per_process::Debug(DebugCategory::NSOLID_ZMQ_AGENT,
                     std::forward<Args>(args)...);
}

template <typename... Args>
inline int PrintZmqError(zmq::ErrorType code, Args&&... args) {
  const char* str = zmq::get_error_str(code);
  if (str) {
    Debug(str, std::forward<Args>(args)...);
  }

  return code;
}

inline void DebugJSON(const char* str, const json& msg) {
  if (per_process::enabled_debug_list.enabled(
        DebugCategory::NSOLID_ZMQ_AGENT)) {
    Debug(str, msg.dump(4).c_str());
  }
}

inline void DebugEvent(uint16_t event, const ZmqHandle& handle) {
  if (per_process::enabled_debug_list.enabled(
        DebugCategory::NSOLID_ZMQ_AGENT)) {
    switch (event) {
#define X(type)                                                                \
      case type:                                                               \
        Debug("[%s] " #type "\n", handle.type_str().c_str());                  \
        break;
          MONITOR_EVENTS(X)
#undef X
      default:
        Debug("[%s] Unrecognized ZMQ socket monitor event on command socket: "
              "%d\n",
              handle.type_str().c_str(),
              event);
    }
  }
}

const int MAX_DATA_BUFFER_SIZE = 100;
const int MAX_AUTH_RETRIES = 20;
const char* kNSOLID_AUTH_URL = "NSOLID_AUTH_URL";
const char* NSOLID_AUTH_URL =
    "https://api.nodesource.com/accounts/auth/saas/zmq-nsolid-saas";
const uint64_t NSEC_BEFORE_WARN = 10000000000;
const uint64_t auth_timer_interval = 500;
const uint64_t invalid_key_timer_interval = 500;
constexpr uint64_t span_timer_interval = 100;
constexpr size_t span_msg_q_min_size = 200;

const char MSG_1[] =
    "{"
    "\"agentId\":\"%s\""
    ",\"app\":%s"
    ",\"requestId\": %s"
    ",\"command\":%s"
    ",\"recorded\":{\"seconds\":%" PRIu64 ",\"nanoseconds\":%" PRIu64 "}"
    ",\"duration\":%d"
    ",\"interval\":%" PRIu64 ",\"version\":%d"
    ",\"body\":%s"
    "}";

const char MSG_2[] =
    "{"
    "\"agentId\":\"%s\""
    ",\"app\":%s"
    ",\"requestId\": null"
    ",\"command\":%s"
    ",\"recorded\":{\"seconds\":%" PRIu64 ",\"nanoseconds\":%" PRIu64 "}"
    ",\"duration\":%d"
    ",\"interval\":%" PRIu64 ",\"version\":%d"
    ",\"body\":%s"
    "}";

const char MSG_4[] =
    "{"
    "\"agentId\":\"%s\""
    ",\"app\":%s"
    ",\"requestId\": %s"
    ",\"command\":%s"
    ",\"recorded\":{\"seconds\":%" PRIu64 ",\"nanoseconds\":%" PRIu64 "}"
    ",\"version\":%d"
    ",\"error\":{\"message\":%s,\"code\":%d}"
    "}";

const char MSG_5[] =
    "{"
    "\"agentId\":\"%s\""
    ",\"app\":%s"
    ",\"recorded\":{\"seconds\":%" PRIu64 ",\"nanoseconds\":%" PRIu64 "}"
    ",\"version\":%d"
    ",\"error\":{\"message\":%s,\"code\":%d}"
    "}";

const char MSG_6[] = "{"
                     "\"agentId\":\"%s\""
                     ",\"app\":%s"
                     ",\"command\":\"exit\""
                     ",\"exit_code\":%d"
                     ",\"version\":%d"
                     ",\"error\":{\"message\":%s,\"stack\":%s,\"code\":%d}"
                     ",\"profile\":%s"
                     "}";

const char MSG_7[] = "{"
                     "\"agentId\":\"%s\""
                     ",\"app\":%s"
                     ",\"command\":\"exit\""
                     ",\"exit_code\":%d"
                     ",\"version\":%d"
                     ",\"error\":null"
                     ",\"profile\":%s"
                     "}";

const char PROCESS_METRICS_MSG[] = "{"
#define V(Type, CName, JSName, MType, Unit) \
  "\"" #JSName "\":%" PRIu64
  NSOLID_PROCESS_METRICS_UINT64_FIRST(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
  ",\"" #JSName "\":%" PRIu64
  NSOLID_PROCESS_METRICS_UINT64(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
  ",\""#JSName"\":%f"
  NSOLID_PROCESS_METRICS_DOUBLE(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
  ",\""#JSName"\":%s"
  NSOLID_PROCESS_METRICS_STRINGS(V)
#undef V
  "}";

const char THREAD_METRICS_MSG[] = "{"
#define V(Type, CName, JSName, MType, Unit) \
  "\"" #JSName "\":%" PRIu64
  NSOLID_ENV_METRICS_UINT64_FIRST(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
  ",\"" #JSName "\":%" PRIu64
  NSOLID_ENV_METRICS_UINT64(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
  ",\""#JSName"\":%f"
  NSOLID_ENV_METRICS_DOUBLE(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
  ",\""#JSName"\":%s"
  NSOLID_ENV_METRICS_STRINGS(V)
#undef V
  "}";

const char SPAN_MSG[] =
    "{"
    "\"id\":\"%s\""
    ",\"parentId\":\"%s\""
    ",\"traceId\":\"%s\""
    ",\"start\":%f"
    ",\"end\":%f"
    ",\"kind\":%d"
    ",\"type\":%d"
    ",\"name\":%s"
    ",\"threadId\":%" PRIu64 ",\"status\":{\"message\":%s,\"code\":%d}"
    ",\"attributes\":%s"
    ",\"events\":[%s]"
    "}";

const char PONG[] = "{\"pong\":true}";

#define ZMQ_JSON_STRINGS(V)                                                    \
  V(kBulkNegotiated, "bulk_negotiated")                                        \
  V(kCode, "code")                                                             \
  V(kCommand, "command")                                                       \
  V(kDataNegotiated, "data_negotiated")                                        \
  V(kDuration, "duration")                                                     \
  V(kExit, "exit")                                                             \
  V(kFlags, "flags")                                                           \
  V(kHeapProfile, "heap_profile")                                              \
  V(kHeapSampling, "heap_sampling")                                            \
  V(kInterval, "interval")                                                     \
  V(kMessage, "message")                                                       \
  V(kMetadata, "metadata")                                                     \
  V(kMetrics, "metrics")                                                       \
  V(kPackages, "packages")                                                     \
  V(kProfile, "profile")                                                       \
  V(kReconfigure, "reconfigure")                                               \
  V(kRequestId, "requestId")                                                   \
  V(kSampleInterval, "sampleInterval")                                         \
  V(kSnapshot, "snapshot")                                                     \
  V(kStackDepth, "stackDepth")                                                 \
  V(kTrackAllocations, "trackAllocations")                                     \
  V(kThreadId, "threadId")                                                     \
  V(kVersion, "version")

#define V(type, str)                                                           \
  static const char type[] = str;
  ZMQ_JSON_STRINGS(V)
#undef V


ZmqContext::ZmqContext() {
  context_ = zmq_ctx_new();
  ASSERT_NOT_NULL(context_);
}

ZmqContext::~ZmqContext() {
  int r;
  while ((r = zmq_ctx_destroy(context_)) && zmq_errno() == EINTR) {
    // yield to avoid this tight loop to block other threads
    std::this_thread::yield();
  }
}

ZmqSocket::ZmqSocket(void* context, int type)
    : handle_(zmq_socket(context, type)),
      linger_(0) {
  if (handle_ == nullptr) {
    ASSERT_EQ(0, zmq_errno());
  }

  const int64_t max_message_size = 4 * 1024 * 1024;
  ASSERT_EQ(
      0, setopt(ZMQ_MAXMSGSIZE, &max_message_size, sizeof(max_message_size)));
  size_t len = sizeof(fd_);
  ASSERT_EQ(0, getopt(ZMQ_FD, &fd_, &len));
}

ZmqSocket::~ZmqSocket() {
  ASSERT_EQ(0, setopt(ZMQ_LINGER, &linger_, sizeof(linger_)));
  zmq_close(handle_);
}

int ZmqSocket::connect(const std::string& endpoint) {
  int r = zmq_connect(handle_, endpoint.c_str());
  if (r == 0) {
    return r;
  }

  return zmq_errno();
}

int ZmqSocket::connect(const ZmqEndpoint& endpoint) {
  return connect(endpoint.to_string());
}

int ZmqSocket::getopt(int option_name, void* optval, size_t* optlen) {
  int r;
  while ((r = zmq_getsockopt(handle_, option_name, optval, optlen)) &&
         zmq_errno() == EINTR) {
    // yield to avoid this tight loop to block other threads
    std::this_thread::yield();
  }

  if (r == 0) {
    return r;
  }

  return zmq_errno();
}

int ZmqSocket::setopt(int option_name, const void* optval, size_t optlen) {
  int r;
  while ((r = zmq_setsockopt(handle_, option_name, optval, optlen)) &&
         zmq_errno() == EINTR) {
    // yield to avoid this tight loop to block other threads
    std::this_thread::yield();
  }

  if (r == 0) {
    return r;
  }

  return zmq_errno();
}

ZmqMonitor::ZmqMonitor(void* context,
                       ZmqHandle& monitorized_handle,
                       const std::string& endpoint)
    : socket_(context, ZMQ_PAIR),
      monitorized_handle_(monitorized_handle),
      endpoint_(endpoint),
      poll_(new nsuv::ns_poll()) {
  // monitor handle events
  ASSERT_EQ(0,
            zmq_socket_monitor(monitorized_handle_.socket_->handle(),
                               endpoint.c_str(),
                               ZMQ_EVENT_ALL));
  ASSERT_EQ(0, socket_.connect(endpoint));
}

void ZmqMonitor::monitor_poll_cb(nsuv::ns_poll*,
                                 int status,
                                 int events,
                                 ZmqMonitor* monitor) {
  void* handle = monitor->socket_.handle();
  auto& zmq_handle = monitor->monitorized_handle_;
  while (true) {
    zmq_msg_t msg;
    zmq_msg_init(&msg);
    if (zmq_msg_recv(&msg, handle, ZMQ_DONTWAIT) == -1) {
      ASSERT_EQ(0, zmq_msg_close(&msg));
      break;
    }

    uint16_t event = *static_cast<uint16_t*>(zmq_msg_data(&msg));
    ASSERT_EQ(0, zmq_msg_close(&msg));

    // Second frame in message contains event address.  This is not
    // useful to us but it has to be dequeued.
    if (zmq_msg_more(&msg)) {
      zmq_msg_init(&msg);
      if (zmq_msg_recv(&msg, handle, 0) == -1) {
        ASSERT_EQ(0, zmq_msg_close(&msg));
        break;
      }
    }

    DebugEvent(event, zmq_handle);

    ASSERT_EQ(0, zmq_msg_close(&msg));
    zmq_handle.handle_event(event);
  }
}

int ZmqMonitor::init(uv_loop_t* loop) {
  int r = poll_->init_socket(loop, socket_.fd());
  if (r != 0) {
    return r;
  }

  // read at least once, in case there are some events ready as zmq uses edge
  // triggered events
  monitor_poll_cb(poll_, 0, 0, this);

  return poll_->start(UV_READABLE, monitor_poll_cb, this);
}

int ZmqMonitor::stop() {
  return poll_->stop();
}

ZmqMonitor::~ZmqMonitor() {
  if (poll_->is_active()) {
    if (!poll_->is_closing()) {
      poll_->close_and_delete();
    }
  } else {
    delete poll_;
  }

  zmq_socket_monitor(
      monitorized_handle_.socket_->handle(), nullptr, ZMQ_EVENT_ALL);
}

ZmqHandle::ZmqHandle(ZmqAgent& agent,
                     Type type)
    : agent_(agent),
      type_(type),
      socket_(new ZmqSocket(agent_.context().context(), get_socket_type())),
      monitor_(
          new ZmqMonitor(agent_.context().context(),
                         *this,
                         get_monitor_endpoint())),
      endpoint_(nullptr),
      connected_(false),
      last_connect_attempt_(0),
      notified_connection_error_(false) {}

ZmqHandle::~ZmqHandle() {
  if (socket_) {
    // In case a profile is sent on exit, don't close the data and bulk channels
    // until all data is sent
    if (connected_ &&
        agent_.profile_on_exit() &&
        (type_ == Type::Data || type_ == Type::Bulk)) {
      socket_->linger(-1);
    } else {
      // Otherwise, if connected, wait 1sec so the remaining messages can be
      // sent.
      socket_->linger(connected_ ? 1000 : 0);
    }
  }
}

//
// Config fields for the handle:
//    endpoint: string
//    pubkey: string
//    disableIpv6: boolean
//    heartbeat: integer
//    HWM: integer
//    bulkHWM: integer
//
int ZmqHandle::config(const json& config) {
  int ret = 0;
  const std::string endpt = get_endpoint_from_config(config);
  if (endpt == "null") {
    return PrintZmqError(zmq::ZMQ_ERROR_NO_ENDPOINT, type_str().c_str());
  }

  ret = endpoint(endpt);
  if (ret != 0) {
    return ret;
  }

  auto iter = config.find("pubkey");
  if (iter != config.end()) {
    ret = encryption(*iter);
    if (ret != 0) {
      return PrintZmqError(zmq::ZMQ_ERROR_ENCRYPTION_ERROR,
                           zmq_strerror(ret),
                           ret,
                           type_str().c_str());
    }
  }

  iter = config.find("disableIpv6");
  if (iter != config.end() && *iter == false) {
    ret = use_ipv6();
    if (ret != 0) {
      return PrintZmqError(
          zmq::ZMQ_ERROR_IPV6, zmq_strerror(ret), ret, type_str().c_str());
    }
  }

  iter = config.find("heartbeat");
  if (iter != config.end()) {
    int hrtbt = *iter;
    ret = heartbeat(hrtbt);
    if (ret != 0) {
      return PrintZmqError(zmq::ZMQ_ERROR_HEARTBEAT,
                           hrtbt,
                           zmq_strerror(ret),
                           ret,
                           type_str().c_str());
    }
  }

  return ret;
}

int ZmqHandle::get_default_port(const ZmqHandle::Type& type) {
    switch (type) {
#define X(type, str, socktype, monitor_endpt, field, negotiated, port)         \
  case type:                                                                   \
    return port;
      HANDLE_TYPES(X)
#undef X
      default:
        ASSERT(true);
        return -1;
    }
  }

// This function is key. It takes the JSON diff between the old and the new
// config and calculates whether the handle needs resetting or not.
bool ZmqHandle::needs_reset(const json& diff,
                            const string_vector& restart_fields) {
  return utils::find_any_fields_in_diff(diff, restart_fields);
}

int ZmqHandle::endpoint(const std::string& endpoint) {
  endpoint_.reset(ZmqEndpoint::create(endpoint, get_default_port(type_)));
  if (endpoint_ == nullptr) {
    return PrintZmqError(
        zmq::ZMQ_ERROR_INVALID_ENDPOINT, endpoint.c_str(), type_str().c_str());
  }

  return 0;
}

int ZmqHandle::encryption(const std::string& storage_pubkey) {
  int ret;

  ret = socket_->setopt(ZMQ_CURVE_SERVERKEY,
                        storage_pubkey.c_str(),
                        storage_pubkey.size());  // or 40
  if (ret != 0) {
    return ret;
  }

  const std::string& pubkey = agent_.public_key();
  ret = socket_->setopt(ZMQ_CURVE_PUBLICKEY, pubkey.c_str(), pubkey.size());
  if (ret != 0) {
    return ret;
  }

  const std::string& privkey = agent_.private_key();
  ret = socket_->setopt(ZMQ_CURVE_SECRETKEY, privkey.c_str(), privkey.size());
  if (ret != 0) {
    return ret;
  }

  return 0;
}

// Sends a hearbeat every `heartbeat` ms and expect to receive data(or the pong)
// within 2*`heartbeat` ms. In addition, tell the remote that these heartbeats
// are expected at least every 2*`heartbeat` ms.
int ZmqHandle::heartbeat(int heartbeat) {
  int ret;
  int heartbeat_timeout = heartbeat << 1;

  ret = socket_->setopt(ZMQ_HEARTBEAT_IVL, &heartbeat, sizeof(heartbeat));
  if (ret != 0) {
    return ret;
  }

  ret = socket_->setopt(
      ZMQ_HEARTBEAT_TIMEOUT, &heartbeat_timeout, sizeof(heartbeat_timeout));
  if (ret != 0) {
    return ret;
  }

  ret = socket_->setopt(
      ZMQ_HEARTBEAT_TTL, &heartbeat_timeout, sizeof(heartbeat_timeout));
  if (ret != 0) {
    return ret;
  }

  return ret;
}

int ZmqHandle::use_ipv6() {
  int ret;
  int use_ipv6 = 1;
  ret = socket_->setopt(ZMQ_IPV6, &use_ipv6, sizeof(use_ipv6));
  if (ret != 0) {
    return ret;
  }

  return 0;
}

int ZmqHandle::init(uv_loop_t* loop) {
  int r = monitor_->init(loop);
  if (r != 0) {
    return r;
  }

  r = socket_->connect(*endpoint_);
  if (r != 0) {
    return PrintZmqError(zmq::ZMQ_ERROR_CONNECTION,
                         zmq_strerror(r),
                         r,
                         type_str().c_str(),
                         endpoint_->to_string().c_str());
  }

  last_connect_attempt_ = uv_hrtime();

  return 0;
}

void ZmqHandle::connected(bool conn) {
  if (connected_ != conn) {
    if (conn) {
      if (notified_connection_error_) {
        notified_connection_error_ = false;
        fprintf(stderr,
                "N|Solid connection to the %s remote established\n",
                type_str().c_str());
      }
    } else {
      last_connect_attempt_ = uv_hrtime();
    }

    // notify the agent
    ASSERT_EQ(0, agent_.update_state_msg().send());
  }

  connected_ = conn;
}

void ZmqHandle::handle_event(uint16_t event) {
  if (event == ZMQ_EVENT_HANDSHAKE_SUCCEEDED) {
    connected(true);
  } else if (event == ZMQ_EVENT_CLOSED || event == ZMQ_EVENT_DISCONNECTED) {
    connected(false);
  } else if (event == ZMQ_EVENT_HANDSHAKE_FAILED_PROTOCOL ||
             event == ZMQ_EVENT_HANDSHAKE_FAILED_NO_DETAIL ||
             event == ZMQ_EVENT_HANDSHAKE_FAILED_AUTH) {
    // In case the handshake fails, it's because some of the keys has been
    // invalidated. Restart negotiating with the next key.
    agent_.handshake_failed();
    connected(false);
    return;
  }

  if (!connected_ &&
      !notified_connection_error_ &&
      uv_hrtime() - last_connect_attempt_ > NSEC_BEFORE_WARN) {
    notified_connection_error_ = true;
    fprintf(stderr,
            "N|Solid warning: %s Unable to connect to the %s remote "
            "on %s, please verify address!  Continuing to try...\n",
            agent_.agent_id().c_str(),
            type_str().c_str(),
            endpoint_->to_string().c_str());
  }
}

std::atomic<bool> ZmqAgent::is_running = { false };

ZmqAgent* ZmqAgent::Inst() {
  static ZmqAgent agent;
  return &agent;
}

ZmqAgent::ZmqAgent()
    : exiting_(false),
      agent_id_(GetAgentId()),
      auth_url_(get_auth_url()),
      http_client_(nullptr),
      auth_retries_(0),
      context_(),
      command_handle_(nullptr),
      data_handle_(nullptr),
      data_ring_buffer_(MAX_DATA_BUFFER_SIZE),
      bulk_handle_(nullptr),
      version_(4),
      proc_metrics_(),
      config_(default_agent_config),
      status_(Unconfigured),
      profile_on_exit_(false),
      cont_cpu_profile_enabled_(false),
      trace_flags_(0),
      status_cb_(nullptr) {
  ASSERT_EQ(0, uv_loop_init(&loop_));
  ASSERT_EQ(0, uv_cond_init(&start_cond_));
  ASSERT_EQ(0, uv_mutex_init(&start_lock_));
  ASSERT_EQ(0, uv_cond_init(&stop_cond_));
  ASSERT_EQ(0, uv_mutex_init(&stop_lock_));
  ASSERT_EQ(0, profile_state_lock_.init(true));
  is_running = true;
}

ZmqAgent::~ZmqAgent() {
  uv_mutex_destroy(&stop_lock_);
  uv_cond_destroy(&stop_cond_);
  uv_mutex_destroy(&start_lock_);
  uv_cond_destroy(&start_cond_);
  ASSERT_EQ(0, uv_loop_close(&loop_));
  is_running = false;
}

int ZmqAgent::start() {
  int r = 0;
  if (status_ == Unconfigured) {
    uv_mutex_lock(&start_lock_);
    r = thread_.create(run, this);
    if (r == 0) {
      while (status_ == Unconfigured) {
        uv_cond_wait(&start_cond_, &start_lock_);
      }
    }

    uv_mutex_unlock(&start_lock_);
  }

  return r;
}

void ZmqAgent::do_start() {
  config_ = default_agent_config;

  uv_mutex_lock(&start_lock_);

  ASSERT_EQ(0, shutdown_.init(&loop_, shutdown_cb, this));

  ASSERT_EQ(0, env_msg_.init(&loop_, env_msg_cb, this));

  ASSERT_EQ(0, metrics_msg_.init(&loop_, metrics_msg_cb, this));

  ASSERT_EQ(0, config_msg_.init(&loop_, config_msg_cb, this));

  ASSERT_EQ(0, OnConfigurationHook(config_agent_cb, this));

  ASSERT_EQ(0, ThreadAddedHook(env_creation_cb, this));

  ASSERT_EQ(0, ThreadRemovedHook(env_deletion_cb, this));

  ASSERT_EQ(0, auth_timer_.init(&loop_));

  ASSERT_EQ(0, invalid_key_timer_.init(&loop_));

  ASSERT_EQ(0, update_state_msg_.init(&loop_, update_state_msg_cb, this));

  ASSERT_EQ(0, start_profiling_msg_.init(&loop_, start_profiling_msg_cb, this));

  ASSERT_EQ(0, metrics_timer_.init(&loop_));

  ASSERT_EQ(0, blocked_loop_msg_.init(&loop_, blocked_loop_msg_cb, this));

  ASSERT_EQ(0, custom_command_msg_.init(&loop_, custom_command_msg_cb, this));

  http_client_.reset(new zmq::ZmqHttpClient(&loop_));

  profile_collector_ = std::make_shared<ProfileCollector>(
    &loop_,
    +[](ProfileCollector::ProfileQStor&& stor, ZmqAgent* agent) {
      agent->got_profile(std::move(stor));
    },
    this);

  status(Initializing);
  uv_cond_signal(&start_cond_);
  uv_mutex_unlock(&start_lock_);
}

int ZmqAgent::stop(bool profile_stopped) {
  int r = 0;
  bool expected = false;
  if (exiting_.compare_exchange_strong(expected, true) == false) {
    // Return as it's already exiting. This should never happen, but just in
    // case.
    return 0;
  }

  if (status_ != Unconfigured) {
    if (profile_stopped) {
      if (!cont_cpu_profile_enabled_.load(std::memory_order_acquire)) {
        profile_on_exit_ = profile_stopped;
      }

      // A pending profile must not prevent process exit indefinitely.
      const uint64_t deadline = uv_hrtime() + 5ULL * 1000000000;
      uv_mutex_lock(&stop_lock_);
      while (pending_profiles()) {
        const uint64_t now = uv_hrtime();
        if (now >= deadline ||
            uv_cond_timedwait(&stop_cond_, &stop_lock_, deadline - now) ==
                UV_ETIMEDOUT) {
          break;
        }
      }

      uv_mutex_unlock(&stop_lock_);
    }

    r = shutdown_.send();
    if (r != 0) {
      return r;
    }

    r = thread_.join();
    if (r != 0) {
      return r;
    }

    status(Unconfigured);
  }

  return r;
}

void ZmqAgent::do_stop() {
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  send_exit();
  SpanCollector::Reset(span_collector_);
  profile_collector_->Close();
  profile_collector_.reset();
  http_client_.reset(nullptr);
  command_handle_.reset(nullptr);
  data_handle_.reset(nullptr);
  bulk_handle_.reset(nullptr);
  auth_timer_.close();
  invalid_key_timer_.close();
  start_profiling_msg_.close();
  update_state_msg_.close();
  config_msg_.close();
  metrics_msg_.close();
  env_msg_.close();
  shutdown_.close();
  metrics_timer_.close();
  blocked_loop_msg_.close();
  custom_command_msg_.close();

  config_.clear();
  saas_.clear();
  auth_retries_ = 0;
}

const string_vector ZmqAgent::metrics_fields = {"/interval",
                                                "/pauseMetrics"};

void ZmqAgent::run(nsuv::ns_thread*, ZmqAgent* agent) {
  USE(uv_thread_setname("NSolidZmqAgent"));
  agent->do_start();
  do {
    ASSERT_EQ(0, uv_run(&agent->loop_, UV_RUN_DEFAULT));
  } while (uv_loop_alive(&agent->loop_));
}

void ZmqAgent::shutdown_cb(nsuv::ns_async*, ZmqAgent* agent) {
  agent->do_stop();
}


void ZmqAgent::env_creation_cb(SharedEnvInst envinst, ZmqAgent* agent) {
  // Check if the agent is already delete or if it's closing
  if (!is_running || agent->env_msg_.is_closing()) {
    return;
  }

  agent->env_msg_q_.enqueue({ envinst, true });
  ASSERT_EQ(0, agent->env_msg_.send());
}


void ZmqAgent::env_deletion_cb(SharedEnvInst envinst, ZmqAgent* agent) {
  // Check if the agent is already delete or if it's closing
  if (!is_running || agent->env_msg_.is_closing()) {
    return;
  }

  uint64_t thread_id = GetThreadId(envinst);

  // If the main thread is gone, ZmqAgent is already gone, so return immediately
  // to avoiding a possible crash.
  if (thread_id == 0) {
    return;
  }

  agent->env_msg_q_.enqueue({ envinst, false });
  ASSERT_EQ(0, agent->env_msg_.send());
}


void ZmqAgent::env_msg_cb(nsuv::ns_async*, ZmqAgent* agent) {
  std::tuple<SharedEnvInst, bool> tup;
  while (agent->env_msg_q_.dequeue(tup)) {
    SharedEnvInst envinst = std::get<0>(tup);
    uint64_t thread_id = GetThreadId(envinst);
    bool creation = std::get<1>(tup);
    if (creation) {
      auto pair = agent->env_metrics_map_.emplace(
        std::piecewise_construct,
        std::forward_as_tuple(GetThreadId(envinst)),
        std::forward_as_tuple(envinst, false));
      ASSERT(pair.second);
    } else {
      ASSERT_EQ(1, agent->env_metrics_map_.erase(thread_id));
    }
  }
}


void ZmqAgent::got_env_metrics(const ThreadMetrics::MetricsStor& stor) {
  ProcessMetrics::MetricsStor proc_stor;

  auto iter = env_metrics_map_.find(stor.thread_id);
  if (iter != env_metrics_map_.end()) {
    iter->second.fetching = false;
    // Store into the completed_env_metrics_ vector so we have easy access once
    // the metrics from all the threads are retrieved. Make a copy of
    // ThreadMetrics to make sure the metrics are still valid even if the
    // thread is gone.
    completed_env_metrics_.push_back(stor);
  }

  bool done = true;
  // Check whether all the env metrics reqs are done.
  for (auto it = env_metrics_map_.begin(); it != env_metrics_map_.end(); ++it) {
    if (it->second.fetching == true) {
      done = false;
      break;
    }
  }

  // If so, send the metrics back to the console
  if (done) {
    ASSERT_EQ(0, proc_metrics_.Update());
    proc_stor = proc_metrics_.Get();
    snprintf(msg_buf_,
             msg_size_,
             PROCESS_METRICS_MSG
#define V(Type, CName, JSName, MType, Unit) \
            , proc_stor.CName
NSOLID_PROCESS_METRICS_NUMBERS(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
            , json(proc_stor.CName).dump().c_str()
NSOLID_PROCESS_METRICS_STRINGS(V)
#undef V
);
    std::string body = "{\"processMetrics\":";
    body += msg_buf_;
    body += ",\"threadMetrics\":[";
    for (auto it = completed_env_metrics_.begin();
        it != completed_env_metrics_.end();
        ++it) {
      snprintf(msg_buf_,
               msg_size_,
               THREAD_METRICS_MSG
#define V(Type, CName, JSName, MType, Unit) \
            , it->CName
NSOLID_ENV_METRICS_NUMBERS(V)
#undef V
#define V(Type, CName, JSName, MType, Unit) \
            , json(it->CName.c_str()).dump().c_str()
NSOLID_ENV_METRICS_STRINGS(V)
#undef V
);
      body += msg_buf_;
      body += ",";
    }

    body.pop_back();
    body += "]}";

    got_metrics(body);
  }
}


void ZmqAgent::metrics_msg_cb(nsuv::ns_async*, ZmqAgent* agent) {
  ThreadMetrics::MetricsStor stor;
  while (agent->metrics_msg_q_.dequeue(stor)) {
    agent->got_env_metrics(stor);
  }
}

// Callback to be registered in nsolid API
void ZmqAgent::config_agent_cb(std::string config, ZmqAgent* agent) {
  // Check if the agent is already delete or if it's closing
  if (!is_running || agent->config_msg_.is_closing()) {
    return;
  }

  agent->config_msg_q_.enqueue(config);
  ASSERT_EQ(0, agent->config_msg_.send());
}

void ZmqAgent::config_msg_cb(nsuv::ns_async*, ZmqAgent* agent) {
  std::string config_str;
  while (agent->config_msg_q_.dequeue(config_str)) {
    json config_msg = json::parse(config_str, nullptr, false);
    // assert because the runtime should never send me an invalid JSON config
    ASSERT(!config_msg.is_discarded());
    // Restore defaults for removed booleans before merging local agent state.
    for (auto it = agent->config_.begin(); it != agent->config_.end(); ++it) {
      if (it->is_boolean() && !config_msg.contains(it.key())) {
        config_msg[it.key()] =
            default_agent_config.value(it.key(), json(nullptr));
      }
    }
    agent->config(config_msg);
    // anytime there's a reconfiguration, notify to check 'ready' state.
    ASSERT_EQ(0, agent->update_state_msg_.send());
  }
}

void ZmqAgent::update_state_msg_cb(nsuv::ns_async*, ZmqAgent* agent) {
  agent->update_state();
}

void ZmqAgent::DeferProfileRegistrationForTesting() {
  DeferProfileRegistrationForTesting(true);
}

void ZmqAgent::DeferProfileRegistrationForTesting(bool defer) {
  defer_profile_registration_for_testing = defer;
}

void ZmqAgent::start_profiling_msg_cb(nsuv::ns_async* handle, ZmqAgent* agent) {
  if (handle != nullptr && defer_profile_registration_for_testing) {
    return;
  }

  StartProfStor stor;
  while (agent->start_profiling_msg_q_.dequeue(stor)) {
    agent->do_start_prof_end(stor.err, stor.req_id, stor.type, stor.thread_id);
  }
}

std::string ZmqAgent::status() const {
  switch (status_) {
#define X(type, str)                                                         \
  case ZmqAgent::type:                                                       \
  {                                                                          \
    return str;                                                              \
  }
  AGENT_STATUS(X)
#undef X
  default:
    ASSERT(false);
  }
}

void ZmqAgent::status_cb(void(*cb)(const std::string&)) {
  // For testing purposes only, it should only be called once
  ASSERT_NULL(status_cb_);
  status_cb_ = cb;
}

int ZmqAgent::setup_metrics_timer(uint64_t period) {
  int r;

  metrics_period_ = period;

  // stop timer if already started
  r = metrics_timer_.stop();
  if (r != 0) {
    return r;
  }

  if (period == 0) {
    return 0;
  }

  return metrics_timer_.start(metrics_timer_cb, 0, period, this);
}

int ZmqAgent::config_sockets(const json& sockets) {
  std::unique_ptr<ZmqEndpoint> command_endpt;
  std::unique_ptr<ZmqEndpoint> data_endpt;
  std::unique_ptr<ZmqEndpoint> bulk_endpt;

  auto it = sockets.find("commandBindAddr");
  if (it != sockets.end()) {
    command_endpt.reset(
      ZmqEndpoint::create(*it,
                          ZmqHandle::get_default_port(ZmqHandle::Command)));
  }

  it = sockets.find("dataBindAddr");
  if (it != sockets.end()) {
    data_endpt.reset(
      ZmqEndpoint::create(*it, ZmqHandle::get_default_port(ZmqHandle::Data)));
  }

  it = sockets.find("bulkBindAddr");
  if (it != sockets.end()) {
    bulk_endpt.reset(
      ZmqEndpoint::create(*it, ZmqHandle::get_default_port(ZmqHandle::Bulk)));
  }

  if (!data_endpt && !bulk_endpt) {
    return 0;
  }

  json new_config = config_;
  if (data_endpt) {
    if (command_endpt && data_endpt->hostname() == command_endpt->hostname()) {
      data_endpt->hostname(command_handle_->endpoint().hostname());
    }

    new_config[kDataNegotiated] = data_endpt->to_string();
  }

  if (bulk_endpt) {
    if (command_endpt && bulk_endpt->hostname() == command_endpt->hostname()) {
      bulk_endpt->hostname(command_handle_->endpoint().hostname());
    }

    new_config[kBulkNegotiated] = bulk_endpt->to_string();
  }

  if (data_endpt || bulk_endpt) {
    // In case at least one of the endpoints have been negotiated, reconfigure
    // the agent
    return config(new_config);
  }

  return 0;
}

int ZmqAgent::send_command_message(const char* command,
                                   const char* request_id,
                                   const char* body) {
  const char* real_body = body ? (strlen(body) ? body : "\"\"") : "null";
  auto recorded = create_recorded(system_clock::now());
  int r;
  if (request_id == nullptr) {
    r = snprintf(msg_buf_,
                 msg_size_,
                 MSG_2,
                 agent_id_.c_str(),
                 json(app_name_).dump().c_str(),
                 json(command).dump().c_str(),
                 std::get<0>(recorded),
                 std::get<1>(recorded),
                 0,
                 metrics_period_,
                 version_,
                 real_body);

  } else {
    const std::string request_id_json = json(request_id).dump();
    r = snprintf(msg_buf_,
                 msg_size_,
                 MSG_1,
                 agent_id_.c_str(),
                 json(app_name_).dump().c_str(),
                 request_id_json.c_str(),
                 json(command).dump().c_str(),
                 std::get<0>(recorded),
                 std::get<1>(recorded),
                 0,
                 metrics_period_,
                 version_,
                 real_body);
  }

  if (r < 0) {
    return r;
  }

  if (r >= msg_size_) {
    resize_msg_buffer(r);
    return send_command_message(command, request_id, body);
  }

  r = send_data_msg(msg_buf_, r);
  if (r < 0) {
    switch (r) {
      case zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE:
        return PrintZmqError(zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE,
                             command);
      default:
        return PrintZmqError(zmq::ZMQ_ERROR_SEND_COMMAND_MESSAGE,
                             zmq_strerror(r),
                             r,
                             command,
                             request_id,
                             body);
    }
  }

  return r;
}

int ZmqAgent::send_data_msg(const char* buf, size_t len) {
  int r = 0;
  if (data_handle_ == nullptr) {
    r = zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE;
    goto push_msg;
  }

  while (!data_ring_buffer_.empty()) {
    std::string& msg = data_ring_buffer_.front();
    r = data_handle_->send(msg.c_str(), msg.size());
    if (r == -1) {
      goto push_msg;
    }

    data_ring_buffer_.pop();
  }

  r = data_handle_->send(buf, len);
  if (r == -1) {
    goto push_msg;
  } else {
    return r;
  }

push_msg:

  data_ring_buffer_.push(std::string(buf, len));
  return r;
}


int ZmqAgent::config_message(const json& message) {
  ASSERT_NOT_NULL(command_handle_.get());
  int ret = 0;
  const json& cfg = message["config"];
  if (!cfg.is_object()) {
    send_error_message("invalid command", 400);
    return UV_EINVAL;
  }
  // get version of the message
  auto it = cfg.find(kVersion);
  if (it != cfg.end() && !it->is_number_integer()) {
    send_error_message("invalid command", 400);
    return UV_EINVAL;
  }
  int version = it == cfg.end() ? 4 : it->get<int>();
  // handle "sockets" field
  it = cfg.find("sockets");
  if (it != cfg.end()) {
    if (!it->is_object()) {
      send_error_message("invalid command", 400);
      return UV_EINVAL;
    }
    for (const char* field :
         {"commandBindAddr", "dataBindAddr", "bulkBindAddr"}) {
      auto addr = it->find(field);
      if (addr != it->end() && !addr->is_string()) {
        send_error_message("invalid command", 400);
        return UV_EINVAL;
      }
    }
    ret = config_sockets(*it);
    if (ret != 0) {
      return ret;
    }
  }

  // Store the protocol version supported by the console;
  version_ = version;
  return ret;
}

void ZmqAgent::command_handler(const std::string& cmd) {
  bool too_deep = false;
  auto check_depth = [&too_deep](int depth, json::parse_event_t, json&) {
    too_deep = too_deep || depth > 64;
    return !too_deep;
  };
  json message = json::parse(cmd, check_depth, false);
  if (too_deep || message.is_discarded() || !message.is_object()) {
    Debug("Rejecting invalid command JSON\n");
    if (data_handle_ != nullptr) send_error_message("invalid command", 400);
    return;
  }

  DebugJSON("Command Received:\n%s\n", message);

  auto it_config = message.find("config");
  if (it_config != message.end()) {
    config_message(message);
    // anytime there's a reconfiguration, notify to check 'ready' state.
    ASSERT_EQ(0, update_state_msg_.send());
    return;
  }

  auto it = message.find(kVersion);
  if (it != message.end()) {
    if (!it->is_number_integer()) {
      Debug("Rejecting invalid command version\n");
      send_error_message("invalid command", 400);
      return;
    }

    // This should almost never happen, only if the runtime was already
    // connected to a console in relay mode and the end-console changed
    // versions. Take that into account and set the version_ to the new value.
    version_ = it->get<int>();
    Debug("Command protocol version: %d\n", version_);
  }

  command_message(message);
}

int ZmqAgent::handshake_failed() {
  return invalid_key_timer_.start(+[](nsuv::ns_timer*, ZmqAgent* agent) {
    agent->reset_command_handle(true);
  }, invalid_key_timer_interval, 0, this);
}

int ZmqAgent::got_metrics(const std::string& metrics) {
  int r;
  cached_metrics_ = metrics;
  r = send_metrics(metrics);
  if (r != 0) {
    return r;
  }

  // See if there are pending metrics to be sent
  for (const auto& req_id : pending_metrics_reqs_) {
    r = send_metrics(metrics, req_id.c_str());
    if (r != 0) {
      return r;
    }
  }

  return 0;
}

// The algorithm to dynamically change the configuration works as follows:
//
// 1 - JSON merge the current config of the agent with the new configuration.
//     This will be the new configuration of the agent.
// 2 - Generate a JSON diff of the new config with the old config.
// 3 - Call `ZmqHandle::needs_reset` on every of the handles (command, data
//     and bind) to decide whether they need to be reset or not.
// 4 - Act accordingly.
//
// If setting the new configuration fails, we don't try to rollback to the
// previous state. Just return error and let the consumer figure out the
// reason of the failure.
//
int ZmqAgent::config(const json& config) {
  int ret;
  json old_config = config_;
  config_.merge_patch(config);
  json diff = json::diff(old_config, config_);
  DebugJSON("Old Config: \n%s\n", old_config);
  DebugJSON("NewConfig: \n%s\n", config_);
  DebugJSON("Diff: \n%s\n", diff);

  {
    auto it = config_.find("contCpuProfile");
    if (it == config_.end() || it->is_boolean()) {
      cont_cpu_profile_enabled_.store(it != config_.end() && it->get<bool>(),
                                      std::memory_order_release);
    }
  }
  if (ZmqHandle::needs_reset(diff, ZmqCommandHandle::restart_fields)) {
    ret = reset_command_handle();
    if (ret != 0) {
      return ret;
    }
  }

  if (utils::find_any_fields_in_diff(diff, { "/blockedLoopThreshold" })) {
    setup_blocked_loop_hooks();
  }

  if (utils::find_any_fields_in_diff(diff, { "/app" })) {
    auto it = config_.find("app");
    if (it != config_.end()) {
      app_name_ = it->get<std::string>();
    }
  }

  // Don't config other endpoints if command handle is not to be configured
  if (command_handle_ != nullptr) {
    if (ZmqHandle::needs_reset(diff, ZmqDataHandle::restart_fields)) {
      nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
      data_handle_.reset(nullptr);
      auto data = ZmqDataHandle::create(*this, config_);
      ret = std::get<int>(data);
      if (ret == 0) {
        data_handle_.reset(std::get<ZmqDataHandle*>(data));
      }
    }

    if (ZmqHandle::needs_reset(diff, ZmqBulkHandle::restart_fields)) {
      bulk_handle_.reset(nullptr);
      auto bulk = ZmqBulkHandle::create(*this, config_);
      ret = std::get<int>(bulk);
      if (ret == 0) {
        bulk_handle_.reset(std::get<ZmqBulkHandle*>(bulk));
      }
    }
  }

  // Configure tracing flags
  if (span_collector_ == nullptr ||
      utils::find_any_fields_in_diff(diff, { "/tracingEnabled",
                                             "/tracingModulesBlacklist" })) {
    auto it = config_.find("tracingEnabled");
    if (it != config_.end()) {
      bool tracing_enabled = *it;
      if (tracing_enabled) {
        trace_flags_ = Tracer::kSpanDns |
                       Tracer::kSpanHttpClient |
                       Tracer::kSpanHttpServer |
                       Tracer::kSpanCustom;
        it = config_.find("tracingModulesBlacklist");
        if (it != config_.end()) {
          const uint32_t blacklisted = *it;
          trace_flags_ &= ~blacklisted;
        }
      } else {
        trace_flags_ = 0;
      }
    } else {
      trace_flags_ = 0;
    }

    SpanCollector::Reset(span_collector_);
    if (trace_flags_) {
      span_collector_ = std::make_shared<SpanCollector>(&loop_,
                                                        trace_flags_,
                                                        span_msg_q_min_size,
                                                        span_timer_interval);
      span_collector_->Collect(+[](const std::vector<Tracer::SpanStor>& spans,
                                   ZmqAgent* agent) {
        if (is_running) {
          agent->got_spans(spans);
        }
      }, this);
    }
  }

  // If metrics timer is not active or if the diff contains metrics fields,
  // recalculate the metrics status. (stop/start/what period)
  if (!metrics_timer_.is_active() ||
      utils::find_any_fields_in_diff(diff, ZmqAgent::metrics_fields)) {
    bool pause = false;
    uint64_t period = 0;
    auto it = config_.find("pauseMetrics");
    if (it != config_.end()) {
      pause = *it;
    }

    if (!pause) {
      it = config_.find(kInterval);
      if (it != config_.end()) {
        period = *it;
      }
    }

    return setup_metrics_timer(period);
  }

  return 0;
}

int ZmqAgent::command_message(const json& message) {
  auto command = message.find(kCommand);
  auto it = message.find(kRequestId);
  auto cancel_it = message.find("cancel");
  if (command == message.end() || !command->is_string() ||
      it == message.end() || !it->is_string() ||
      (cancel_it != message.end() && !cancel_it->is_boolean())) {
    Debug("Rejecting command with invalid command, requestId or cancel\n");
    send_error_message("invalid command", 400);
    return UV_EINVAL;
  }
  const std::string type = command->get<std::string>();
  const std::string req_id = it->get<std::string>();
  // Reply helpers use C strings, which cannot preserve embedded NULs.
  if (req_id.find('\0') != std::string::npos) {
    send_error_message("invalid command", 400);
    return UV_EINVAL;
  }

  // The cancel request only makes sense for asynchronous ops.
  // In the nsolid 3.x agent only "packages" and profiling commands were
  // cancelable
  bool cancel = false;
  it = message.find("cancel");
  if (it != message.end()) {
    cancel = message["cancel"];
    if (cancel == true) {
      if (type == kMetrics) {
        pending_metrics_reqs_.erase(req_id);
      }

      return 0;
    }
  }

  if (type == kHeapProfile) {
    return start_heap_profiling(message, req_id);
  }

  if (type == kHeapSampling) {
    return start_heap_sampling(message, req_id);
  }

  if (type == "info") {
    return send_info(req_id.c_str());
  }

  if (type == kMetrics) {
    if (!cached_metrics_.empty()) {
      return send_metrics(cached_metrics_, req_id.c_str());
    }

    // What happens if no cached metrics? It's clearly
    // a corner case but maybe an acceptable strategy is:
    // - keeping a list of pending metrics requests.
    // - free the pending requests list if a cancel is received.
    // - once the cached metrics are available, send responses for remaining
    //   requests in the list.
    pending_metrics_reqs_.insert(req_id);
    return 0;
  }

  if (type == kPackages) {
    return send_packages(req_id.c_str());
  }

  if (type == "ping") {
    return send_pong(req_id);
  }

  if (type == kProfile) {
    return start_profiling(message, req_id);
  }

  if (type == kReconfigure) {
    return reconfigure(message, req_id);
  }

  if (type == kSnapshot) {
    return start_heap_snapshot(message, req_id);
  }

  if (type == "startup_times") {
    return send_startup_times(req_id);
  }

  if (type == "xping") {
    return handle_xping(message, req_id);
  }

  // otherwise type corresponds to the name of a custom command
  // for the moment just use the main thread
  json args;
  it = message.find("args");
  if (it != message.end()) {
    args = *it;
  }

  return CustomCommand(GetMainEnvInst(),
                       req_id,
                       type,
                       args.dump(),
                       custom_command_cb,
                       this);
}

void ZmqAgent::metrics_timer_cb(nsuv::ns_timer*, ZmqAgent* agent) {
  // To avoid extra-allocations the EnvMetrics collection works in the following
  // way:
  // 1) Every time a new Enviroment is created a new `EnvMetricsStor` is added
  //    to `env_metrics_map_`. The opposite also applies: when an Environment is
  //    destroyed, the `EnvMetricsStor` is deleted from `env_metrics_map_`.
  // 2) The `EnvMetricsStor.env_metrics_` field is used to store the env metrics
  //    of a specific thread for every `metrics_timer` period. It's important to
  //    note that the same `ThreadMetrics` instance is reused on every period in
  //    order to avoid extra heap allocations. This works on the assumption that
  //    ThreadMetrics collection from different periods cannot overlap.
  // 3) On ThreadMetrics of a specific thread retrieval, the
  //    `EnvMetricsStor.fetching` field is set to true. The opposite also holds:
  //    on ThreadMetrics completion of a specific thread completion, the
  //    `EnvMetricsStor.fetching` field is set to false. This field is used to
  //    detect when the metrics from every active thread have been retrieved.
  // 4) Also, on completion, the metrics are stored in the
  //    `completed_env_metrics_` vector from where they're easily traversed in
  //    order to create the `ThreadMetrics` object.
  //
  // Reset the list of completed env metrics.
  agent->completed_env_metrics_.clear();
  for (auto it = agent->env_metrics_map_.begin();
       it != agent->env_metrics_map_.end();
       ++it) {
    EnvMetricsStor& stor = std::get<1>(*it);
    // Reset fetching flag.
    stor.fetching = false;
    // Retrieve metrics from the Metrics API. Ignore any return error since
    // there's nothing to be done.
    int r = stor.t_metrics->Update(env_metrics_cb, agent);
    if (r == 0)
      stor.fetching = true;
  }
}

void ZmqAgent::env_metrics_cb(SharedThreadMetrics metrics, ZmqAgent* agent) {
  // Check if the agent is already delete or it's closing
  if (!is_running || agent->metrics_msg_.is_closing()) {
    return;
  }

  agent->metrics_msg_q_.enqueue(metrics->Get());
  ASSERT_EQ(0, agent->metrics_msg_.send());
}

std::pair<int64_t, int64_t>
ZmqAgent::create_recorded(const time_point<system_clock>& ts) const {
  using std::chrono::duration_cast;
  using std::chrono::seconds;
  using std::chrono::nanoseconds;

  system_clock::duration dur = ts.time_since_epoch();
  return { duration_cast<seconds>(dur).count(),
           duration_cast<nanoseconds>(dur % seconds(1)).count() };
}

ZmqAgent::ZmqCommandError ZmqAgent::create_command_error(
    const std::string& command, int err) const {
  ZmqCommandError cmd_error;
  switch (err) {
    case UV_EEXIST:
      cmd_error.code = 409;
      if (command == kProfile || command == kHeapProfile) {
        cmd_error.message = "Profile already in progress";
      } else if (command == kSnapshot) {
        cmd_error.message = "Snapshot already in progress";
      } else if (command == kHeapSampling) {
        cmd_error.message = "Heap Sampling already in progress";
      }
    break;
    case UV_EINVAL:
      cmd_error.code = 422;
      cmd_error.message = "Invalid arguments";
    break;
    case UV_ENOTCONN:
      cmd_error.code = 500;
      cmd_error.message = "No conection with the console";
    break;
    case UV_EBADF:
    case UV_ESRCH:
      cmd_error.code = 410;
      cmd_error.message = "Thread already gone";
    break;
    default:
      cmd_error.code = 500;
      char err_str[20];
      uv_err_name_r(err, err_str, sizeof(err_str));
      if (command == kProfile) {
        cmd_error.message = std::string("Profile creation failure: ");
      } else {
        cmd_error.message = std::string("Snapshot creation failure: ");
      }

      cmd_error.message += err_str;
  }

  return cmd_error;
}

void ZmqAgent::send_error_message(const std::string& msg,
                                  uint32_t code) {
  auto recorded = create_recorded(system_clock::now());
  int r = snprintf(msg_buf_,
                   msg_size_,
                   MSG_5,
                   agent_id_.c_str(),
                   json(app_name_).dump().c_str(),
                   std::get<0>(recorded),
                   std::get<1>(recorded),
                   version_,
                   json(msg).dump().c_str(),
                   code);

  if (r < 0) {
    return;
  }

  if (r >= msg_size_) {
    resize_msg_buffer(r);
    r = snprintf(msg_buf_,
                 msg_size_,
                 MSG_5,
                 agent_id_.c_str(),
                 json(app_name_).dump().c_str(),
                 std::get<0>(recorded),
                 std::get<1>(recorded),
                 version_,
                 json(msg).dump().c_str(),
                 code);
  }

  ASSERT_LT(r, msg_size_);

  r = send_data_msg(msg_buf_, r);
  if (r == -1) {
    return;
  }
}

int ZmqAgent::send_error_command_message(const std::string& req_id,
                                         const std::string& command,
                                         const ZmqCommandError& err) {
  const std::string req_id_json = json(req_id).dump();
  auto recorded = create_recorded(system_clock::now());
  int r = snprintf(msg_buf_,
                   msg_size_,
                   MSG_4,
                   agent_id_.c_str(),
                   json(app_name_).dump().c_str(),
                   req_id_json.c_str(),
                   json(command).dump().c_str(),
                   std::get<0>(recorded),
                   std::get<1>(recorded),
                   version_,
                   json(err.message).dump().c_str(),
                   err.code);

  if (r < 0) {
    return r;
  }

  if (r >= msg_size_) {
    resize_msg_buffer(r);
    r = snprintf(msg_buf_,
                 msg_size_,
                 MSG_4,
                 agent_id_.c_str(),
                 json(app_name_).dump().c_str(),
                 req_id_json.c_str(),
                 json(command).dump().c_str(),
                 std::get<0>(recorded),
                 std::get<1>(recorded),
                 version_,
                 json(err.message).dump().c_str(),
                 err.code);
  }

  ASSERT_LT(r, msg_size_);

  r = send_data_msg(msg_buf_, r);
  if (r < 0) {
    switch (r) {
      case zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE:
        return PrintZmqError(zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE,
                             command);
      default:
        return PrintZmqError(zmq::ZMQ_ERROR_SEND_COMMAND_MESSAGE,
                             zmq_strerror(zmq_errno()),
                             zmq_errno(),
                             command,
                             msg_buf_,
                             data_handle_->endpoint().to_string().c_str());
    }
  }

  return r;
}

int ZmqAgent::send_error_response(const std::string& req_id,
                                  const std::string& command,
                                  int err) {
  send_error_command_message(req_id,
                             command,
                             create_command_error(command, err));
  return err;
}

void ZmqAgent::send_exit() {
  auto* error = GetExitError();
  int exit_code = GetExitCode();

  int r;
  ProfileState& cpu_profile_state = profile_state_[kCpu];
  const std::string profile =
      !profile_on_exit_ || cpu_profile_state.last_main_profile.empty()
          ? "null"
          : json(cpu_profile_state.last_main_profile).dump();
  if (error == nullptr) {
    r = snprintf(msg_buf_,
                 msg_size_,
                 MSG_7,
                 agent_id_.c_str(),
                 json(app_name_).dump().c_str(),
                 exit_code,
                 version_,
                 profile.c_str());
  } else {
    // Use nlohmann::json to properly escape the error message and stack.
    nlohmann::json jmsg(std::get<0>(*error));
    nlohmann::json jstack(std::get<1>(*error));
    r = snprintf(msg_buf_,
                 msg_size_,
                 MSG_6,
                 agent_id_.c_str(),
                 json(app_name_).dump().c_str(),
                 exit_code,
                 version_,
                 jmsg.dump().c_str(),
                 jstack.dump().c_str(),
                 500,
                 profile.c_str());
  }

  ASSERT_GT(r, 0);

  if (r >= msg_size_) {
    resize_msg_buffer(r);
    return send_exit();
  }

  r = send_data_msg(msg_buf_, r);
  if (r < 0) {
    switch (r) {
      case zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE:
        PrintZmqError(zmq::ZMQ_ERROR_SEND_COMMAND_NO_DATA_HANDLE, kExit);
      break;
      default:
        PrintZmqError(zmq::ZMQ_ERROR_SEND_COMMAND_MESSAGE,
                      zmq_strerror(zmq_errno()),
                      zmq_errno(),
                      kExit,
                      msg_buf_,
                      data_handle_->endpoint().to_string().c_str());
    }
  }
}

int ZmqAgent::send_info(const char* request_id) {
  return send_command_message("info", request_id, GetProcessInfo().c_str());
}

int ZmqAgent::send_metrics(const std::string& metrics,
                           const char* request_id) {
  return send_command_message(kMetrics, request_id, metrics.c_str());
}

int ZmqAgent::send_packages(const char* request_id) {
  std::string packs;
  int er;

  er = ModuleInfo(GetMainEnvInst(), &packs);
  if (er)
    return send_error_response(request_id, kPackages, er);

  json modules = json::parse(packs, nullptr, false);
  if (!modules.is_array()) {
    return send_error_response(request_id, kPackages, UV_EINVAL);
  }
  for (auto& module : modules) {
    if (module.is_object()) module.erase("nsolid");
  }
  const std::string packages = json({{"packages", modules}}).dump();
  return send_command_message(kPackages, request_id, packages.c_str());
}

int ZmqAgent::send_pong(const std::string& req_id) {
  return send_command_message("ping", req_id.c_str(), PONG);
}

int ZmqAgent::send_startup_times(const std::string& req_id) {
  std::string startup;
  int er;

  er = GetStartupTimes(GetMainEnvInst(), &startup);
  if (er)
    return send_error_response(req_id, "startup_times", er);
  return send_command_message("startup_times", req_id.c_str(), startup.c_str());
}

int ZmqAgent::handle_xping(const json& message,
                           const std::string& req_id) {
  auto it = message.find("args");
  if (it != message.end()) {
    json args = *it;
    it = args.find("restart");
    if (it != args.end()) {
      if (!it->is_boolean()) {
        send_error_message("invalid command", 400);
        return UV_EINVAL;
      }
      bool restart = *it;
      if (restart) {
        reset_command_handle(false);
        return 0;
      }
    }
  }

  return send_command_message("xping", req_id.c_str(), PONG);
}

void ZmqAgent::loop_blocked(SharedEnvInst envinst,
                            std::string body,
                            ZmqAgent* agent) {
  // Check if the agent is already delete or it's closing
  if (!is_running || agent->blocked_loop_msg_.is_closing()) {
    return;
  }

  agent->blocked_loop_msg_q_.enqueue({ true, body, GetThreadId(envinst) });
  ASSERT_EQ(0, agent->blocked_loop_msg_.send());
}

void ZmqAgent::loop_unblocked(SharedEnvInst envinst,
                              std::string body,
                              ZmqAgent* agent) {
  // Check if the agent is already delete or it's closing
  if (!is_running || agent->blocked_loop_msg_.is_closing()) {
    return;
  }

  agent->blocked_loop_msg_q_.enqueue({ false,
                                       body,
                                       GetThreadId(envinst) });
  ASSERT_EQ(0, agent->blocked_loop_msg_.send());
}

void ZmqAgent::blocked_loop_msg_cb(nsuv::ns_async*, ZmqAgent* agent) {
  std::tuple<bool, std::string, uint64_t> tup;
  while (agent->blocked_loop_msg_q_.dequeue(tup)) {
    bool blocked = std::get<bool>(tup);
    const char* cmd = blocked ? "loop_blocked" : "loop_unblocked";
    agent->send_command_message(cmd,
                                nullptr,
                                std::get<std::string>(tup).c_str());
  }
}

void ZmqAgent::setup_blocked_loop_hooks() {
  auto it = config_.find("blockedLoopThreshold");
  if (it != config_.end()) {
    uint64_t threshold = *it;
    OnBlockedLoopHook(threshold, loop_blocked, this);
    OnUnblockedLoopHook(loop_unblocked, this);
  }
}

void ZmqAgent::custom_command_msg_cb(nsuv::ns_async*, ZmqAgent* agent) {
  custom_command_msg_q_tp_ tup;
  while (agent->custom_command_msg_q_.dequeue(tup)) {
    agent->got_custom_command_response(std::move(std::get<0>(tup)),
                                       std::move(std::get<1>(tup)),
                                       std::move(std::get<2>(tup)),
                                       std::move(std::get<3>(tup)),
                                       std::move(std::get<4>(tup)));
  }
}

void ZmqAgent::got_custom_command_response(
    const std::string& req_id,
    const std::string& command,
    int status,
    const std::pair<bool, std::string>& error,
    const std::pair<bool, std::string>& value) {

  if (!data_handle_) {
    return;
  }

  if (status != 0) {
    std::string msg;
    if (status == UV_ENOENT) {
      msg = "NSolid Agent: no command handler installed for `" + command + "`";
    } else {
      char err_str[20];
      uv_err_name_r(status, err_str, sizeof(err_str));
      msg += "NSolid Agent: custom command error `";
      msg += err_str;
      msg += "`";
    }

    ZmqCommandError cmd_error { msg, 500 };
    send_error_command_message(req_id, command, cmd_error);
    return;
  }

  ASSERT(error.first != value.first);
  if (value.first) {
    send_command_message(command.c_str(),
                         req_id.c_str(),
                         value.second.c_str());
  } else {
    ZmqCommandError cmd_error { error.second, 500 };
    send_error_command_message(req_id, command, cmd_error);
  }
}

void ZmqAgent::custom_command_cb(std::string req_id,
                                 std::string command,
                                 int status,
                                 std::pair<bool, std::string> error,
                                 std::pair<bool, std::string> value,
                                 ZmqAgent* agent) {
  agent->custom_command_msg_q_.enqueue({
    req_id,
    command,
    status,
    error,
    value
  });

  ASSERT_EQ(0, agent->custom_command_msg_.send());
}

void ZmqAgent::got_spans(const std::vector<Tracer::SpanStor>& spans) {
  if (spans.empty()) {
    return;
  }

  std::string spans_str = "{\"spans\":[";
  for (const Tracer::SpanStor& stor : spans) {
    json attrs = json::parse(stor.attrs, nullptr, false);
    if (!attrs.is_object()) {
      attrs = json::object();
    }
    for (const std::string& a : stor.extra_attrs) {
      json attr = json::parse(a, nullptr, false);
      if (attr.is_object()) {
        attrs.merge_patch(attr);
      }
    }

    std::string events;
    for (const std::string& event : stor.events) {
      events += event;
      events += ",";
    }

    if (!events.empty()) {
      events.pop_back();
    }

    int r = snprintf(msg_buf_,
                     msg_size_,
                     SPAN_MSG,
                     stor.span_id.c_str(),
                     stor.parent_id.c_str(),
                     stor.trace_id.c_str(),
                     stor.start,
                     stor.end,
                     stor.kind,
                     stor.type,
                     json(stor.name).dump().c_str(),
                     stor.thread_id,
                     json(stor.status_msg).dump().c_str(),
                     stor.status_code,
                     attrs.dump().c_str(),
                     events.c_str());
    ASSERT_GT(r, 0);
    if (r >= msg_size_) {
      resize_msg_buffer(r);
      r = snprintf(msg_buf_,
                   msg_size_,
                   SPAN_MSG,
                   stor.span_id.c_str(),
                   stor.parent_id.c_str(),
                   stor.trace_id.c_str(),
                   stor.start,
                   stor.end,
                   stor.kind,
                   stor.type,
                   json(stor.name).dump().c_str(),
                   stor.thread_id,
                   json(stor.status_msg).dump().c_str(),
                   stor.status_code,
                   attrs.dump().c_str(),
                   events.c_str());
    }
    ASSERT_LT(r, msg_size_);
    spans_str += msg_buf_;
    spans_str += ",";
  }

  spans_str.pop_back();
  spans_str += "]}";

  send_command_message("tracing", nullptr, spans_str.c_str());
}

bool ZmqAgent::pending_profiles() const {
  // Check if there are any pending profiles on every profile_state_ by checking
  // the nr_profiles field of each
  for (const auto& p : profile_state_) {
    if (p.nr_profiles > 0) {
      return true;
    }
  }

  return false;
}

void ZmqAgent::check_exit_on_profile() {
  if (exiting_ && pending_profiles() == false) {
    uv_mutex_lock(&stop_lock_);
    uv_cond_signal(&stop_cond_);
    uv_mutex_unlock(&stop_lock_);
  }
}

void ZmqAgent::got_profile(const ProfileCollector::ProfileQStor& stor) {
  switch (stor.type) {
    case kCpu:
    {
      CPUProfileOptions opts = std::get<CPUProfileOptions>(stor.options);
      do_got_prof(stor.type,
                  opts.thread_id,
                  stor.status,
                  stor.profile);
    }
    break;
    case kHeapProf:
    {
      HeapProfileOptions opts = std::get<HeapProfileOptions>(stor.options);
      do_got_prof(stor.type,
                  opts.thread_id,
                  stor.status,
                  stor.profile);
    }
    break;
    case kHeapSampl:
    {
      HeapSamplingOptions opts = std::get<HeapSamplingOptions>(stor.options);
      do_got_prof(stor.type,
                  opts.thread_id,
                  stor.status,
                  stor.profile);
    }
    break;
    case kHeapSnapshot:
    {
      HeapSnapshotOptions opts = std::get<HeapSnapshotOptions>(stor.options);
      do_got_prof(stor.type,
                  opts.thread_id,
                  stor.status,
                  stor.profile);
    }
    break;
    default:
      ASSERT(false);
  }
  if (defer_profile_registration_for_testing && stor.profile.empty()) {
    // Deliver the queued notifications after the terminal result.
    start_profiling_msg_cb(nullptr, this);
  }
}

void ZmqAgent::do_got_prof(ProfileType type,
                           uint64_t thread_id,
                           int status,
                           const std::string& profile) {
  const char* cmd = ProfileTypeStr[type];
  const char* stop_cmd = ProfileTypeStopStr[type];
  bool profileStreamComplete = profile.length() == 0;
  ProfileStor prof_stor;
  {
    ScopedExitSignalBlock block_signals;
    nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
    ProfileState& profile_state = profile_state_[type];
    // get and remove associated data from pending_profiles_map
    auto it = profile_state.pending_profiles_map.find(thread_id);
    if (exiting_ && it == profile_state.pending_profiles_map.end()) {
      // A start racing with stop may finish after its registration was
      // rejected.
      return;
    }
    ASSERT(it != profile_state.pending_profiles_map.end());
    prof_stor = it->second;
    if (profileStreamComplete) {
      profile_state.pending_profiles_map.erase(it);
      if (prof_stor.counted) {
        profile_state.nr_profiles--;
      }
    } else {
      it->second.start_response_sent = true;
    }
  }

  // Results can reach the agent before the JS start-notification queue.
  if (!prof_stor.start_response_sent) {
    send_command_message(cmd, prof_stor.req_id.c_str(), nullptr);
  }

  if (type != kHeapSnapshot && thread_id == 0 &&
      (profile_on_exit_ || EnvList::Inst()->exiting())) {
    // Store the req_id of the main thread profile
    profile_state_[type].last_main_profile = status < 0 ? "" : prof_stor.req_id;
  }

  // Signal completion even when a backend error prevents sending the response.
  if (type != kHeapSnapshot) {
    check_exit_on_profile();
  }

  if (status < 0) {
    // Send error message back
    send_error_response(prof_stor.req_id, cmd, status);
    return;
  }

  // send profile_stop command reponse thru data channel
  // only if the profile is complete
  if (type != kHeapSnapshot && profileStreamComplete) {
    int r = send_command_message(stop_cmd,
                                 prof_stor.req_id.c_str(),
                                 nullptr);
    if (r < 0) {
      return;
    }
  }

  // send profile chunks thru the bulk channel
  if (bulk_handle_) {
    // Access the metadata field from the options variant
    json metadata;
    std::visit([&metadata](auto&& option) { metadata = option.metadata; },
               prof_stor.options);
    const json envelope = {
        {"agentId", agent_id_},
        {"app", app_name_},
        {"requestId", prof_stor.req_id},
        {"command", cmd},
        {"duration", uv_hrtime() / 1000000 - prof_stor.timestamp},
        {"metadata", std::move(metadata)},
        {"complete", profileStreamComplete},
        {"threadId", thread_id},
        {"version", version_}};
    bulk_handle_->send(envelope.dump(), profile);
  }
}

int ZmqAgent::do_start_prof_init(const nlohmann::json& message,
                                 const std::string& req_id,
                                 ProfileType type,
                                 ProfileOptions& options) {
  // Config changes must take effect before the agent's config queue is drained.
  const json config = json::parse(GetConfig(), nullptr, false);
  ASSERT(!config.is_discarded());
  auto config_it = config.find("assetsEnabled");
  if (config_it != config.end() && config_it->is_boolean() &&
      !config_it->get<bool>()) {
    return UV_EINVAL;
  }

  bool redact_snapshots = false;
  config_it = config.find("redactSnapshots");
  if (config_it != config.end() && config_it->is_boolean()) {
    redact_snapshots = config_it->get<bool>();
  }

  StartProfiling start_profiling = nullptr;
  switch (type) {
    case ProfileType::kCpu:
      start_profiling = &ZmqAgent::do_start_cpu_prof;
      break;
    case ProfileType::kHeapProf:
      std::get<HeapProfileOptions>(options).redacted = redact_snapshots;
      start_profiling = &ZmqAgent::do_start_heap_prof;
      break;
    case ProfileType::kHeapSampl:
      start_profiling = &ZmqAgent::do_start_heap_sampl;
      break;
    case ProfileType::kHeapSnapshot:
      std::get<HeapSnapshotOptions>(options).redacted = redact_snapshots;
      start_profiling = &ZmqAgent::do_start_heap_snapshot;
      break;
    default:
      ASSERT(false);
  }

  ScopedExitSignalBlock block_signals;
  SharedProfileCollector collector;
  {
    nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
    if (exiting_ || !profile_collector_ || !data_handle_) {
      // Don't send error message back as there's actually no connection
      return UV_ENOTCONN;
    }
    collector = profile_collector_;
  }

  auto it = message.find("args");
  if (it == message.end() || !it->is_object()) {
    return UV_EINVAL;
  }

  json args = *it;
  it = args.find(kThreadId);
  if (it == args.end() || !it->is_number_unsigned()) {
    return UV_EINVAL;
  }

  uint64_t thread_id = *it;

  uint64_t duration = 0;
  if (type != kHeapSnapshot) {
    it = args.find(kDuration);
    if (it == args.end() || !it->is_number_unsigned()) {
      return UV_EINVAL;
    }

    duration = *it;
  }

  it = args.find(kMetadata);

  json metadata;
  if (it != args.end()) {
    metadata = *it;
  }

  // Set common fields in options
  std::visit([&](auto& opt) {
    opt.thread_id = thread_id;
    opt.duration = duration;
    opt.metadata = std::move(metadata);
  }, options);

  // A heap profile ends in a heap snapshot, so it is disabled with snapshots.
  config_it = config.find("disableSnapshots");
  if ((type == ProfileType::kHeapSnapshot || type == ProfileType::kHeapProf) &&
      config_it != config.end() && config_it->is_boolean() &&
      config_it->get<bool>()) {
    return UV_EINVAL;
  }

  // Reserve before native collection, including starts on the JS thread.
  {
    nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
    if (exiting_) {
      return UV_ENOTCONN;
    }
    ProfileState& profile_state = profile_state_[type];
    auto iter = profile_state.pending_profiles_map.emplace(
        thread_id, ProfileStor{req_id, uv_hrtime() / 1000000, options});
    if (!iter.second) {
      return UV_EEXIST;
    }
  }

  // Native starts must not hold the lifecycle lock needed by shutdown.
  int err = (this->*start_profiling)(args, options, collector);
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  auto& profiles = profile_state_[type].pending_profiles_map;
  auto pending = profiles.find(thread_id);
  const bool reserved =
      pending != profiles.end() && pending->second.req_id == req_id;
  if (err != 0 || exiting_) {
    if (reserved) profiles.erase(pending);
    return err != 0 ? err : UV_ENOTCONN;
  }
  if (reserved) pending->second.options = options;
  return 0;
}

int ZmqAgent::do_start_prof_end(int err,
                                const std::string& req_id,
                                ProfileType type,
                                uint64_t thread_id) {
  // Don't extend the exit wait with profiles whose completion may not progress.
  if (exiting_ || EnvList::Inst()->exiting()) {
    return UV_ENOTCONN;
  }

  const char* cmd = ProfileTypeStr[type];
  if (err != 0) {
    return send_error_response(req_id, cmd, err);
  }

  // A result may already have sent the start response and removed this entry.
  bool send_response;
  {
    ScopedExitSignalBlock block_signals;
    nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
    ProfileState& state = profile_state_[type];
    auto it = state.pending_profiles_map.find(thread_id);
    if (it == state.pending_profiles_map.end() || it->second.req_id != req_id) {
      return 0;
    }
    ProfileStor& stor = it->second;
    // Only agent-loop registration enrolls a request in the shutdown wait.
    if (type != kHeapSnapshot && !stor.counted) {
      stor.counted = true;
      state.nr_profiles++;
    }
    send_response = !stor.start_response_sent;
    stor.start_response_sent = true;
  }
  return send_response ? send_command_message(cmd, req_id.c_str(), nullptr) : 0;
}

int ZmqAgent::do_start_cpu_prof(const nlohmann::json&,
                                ProfileOptions& opts,
                                const SharedProfileCollector& collector) {
  CPUProfileOptions& options = std::get<CPUProfileOptions>(opts);
  Debug("Starting CPU profile for thread %lu, duration: %lu\n",
        options.thread_id,
        options.duration);
  return collector->StartCPUProfile(options);
}

int ZmqAgent::do_start_heap_prof(const nlohmann::json& args,
                                 ProfileOptions& opts,
                                 const SharedProfileCollector& collector) {
  auto it = args.find(kTrackAllocations);
  if (it == args.end() || !it->is_boolean()) {
    return UV_EINVAL;
  }

  HeapProfileOptions& options = std::get<HeapProfileOptions>(opts);
  options.track_allocations = *it;
  Debug("Starting Heap profile for thread %lu, duration: %lu\n",
        options.thread_id,
        options.duration);

  return collector->StartHeapProfile(options);
}

int ZmqAgent::do_start_heap_sampl(const nlohmann::json& args,
                                  ProfileOptions& opts,
                                  const SharedProfileCollector& collector) {
  HeapSamplingOptions& options = std::get<HeapSamplingOptions>(opts);
  auto it = args.find(kSampleInterval);
  if (it != args.end()) {
    if (!it->is_number_unsigned()) {
      return UV_EINVAL;
    }

    options.sample_interval = *it;
  }

  it = args.find(kStackDepth);
  if (it != args.end()) {
    if (!it->is_number_unsigned()) {
      return UV_EINVAL;
    }

    options.stack_depth = *it;
  }

  it = args.find(kFlags);
  if (it != args.end()) {
    if (!it->is_number_unsigned()) {
      return UV_EINVAL;
    }

    options.flags = *it;
  }

  Debug("Starting Heap sampling for thread %lu, duration: %lu\n",
        options.thread_id,
        options.duration);

  return collector->StartHeapSampling(options);
}

int ZmqAgent::do_start_heap_snapshot(const nlohmann::json&,
                                     ProfileOptions& opts,
                                     const SharedProfileCollector& collector) {
  HeapSnapshotOptions& options = std::get<HeapSnapshotOptions>(opts);
  Debug("Starting Heap Snapshot for thread %lu\n", options.thread_id);

  return collector->StartHeapSnapshot(options);
}

int ZmqAgent::start_profiling(const json& message,
                              const std::string& req_id) {
  ProfileOptions options = CPUProfileOptions();
  int ret = do_start_prof_init(message, req_id, ProfileType::kCpu, options);
  return do_start_prof_end(ret,
                           req_id,
                           ProfileType::kCpu,
                           std::get<CPUProfileOptions>(options).thread_id);
}

int ZmqAgent::start_profiling_from_js(const nlohmann::json& message) {
  if (exiting_ || status_ == Unconfigured) {
    return UV_ENOTCONN;
  }

  const std::string req_id = utils::generate_unique_id();
  ProfileOptions options = CPUProfileOptions();
  int ret = do_start_prof_init(message, req_id, ProfileType::kCpu, options);
  ScopedExitSignalBlock block_signals;
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  if (exiting_) {
    return UV_ENOTCONN;
  }

  start_profiling_msg_q_.enqueue(
      {ret,
       req_id,
       ProfileType::kCpu,
       std::get<CPUProfileOptions>(options).thread_id});
  ASSERT_EQ(0, start_profiling_msg_.send());
  return ret;
}

int ZmqAgent::start_heap_profiling(const json& message,
                                   const std::string& req_id) {
  ProfileOptions options = HeapProfileOptions();
  int ret =
      do_start_prof_init(message, req_id, ProfileType::kHeapProf, options);
  return do_start_prof_end(ret,
                           req_id,
                           ProfileType::kHeapProf,
                           std::get<HeapProfileOptions>(options).thread_id);
}

int ZmqAgent::start_heap_profiling_from_js(const nlohmann::json& message) {
  if (exiting_ || status_ == Unconfigured) {
    return UV_ENOTCONN;
  }

  const std::string req_id = utils::generate_unique_id();
  ProfileOptions options = HeapProfileOptions();
  int ret =
      do_start_prof_init(message, req_id, ProfileType::kHeapProf, options);
  ScopedExitSignalBlock block_signals;
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  if (exiting_) {
    return UV_ENOTCONN;
  }

  start_profiling_msg_q_.enqueue(
      {ret,
       req_id,
       ProfileType::kHeapProf,
       std::get<HeapProfileOptions>(options).thread_id});
  ASSERT_EQ(0, start_profiling_msg_.send());
  return ret;
}

int ZmqAgent::start_heap_sampling(const json& message,
                                  const std::string& req_id) {
  ProfileOptions options = HeapSamplingOptions();
  int ret =
      do_start_prof_init(message, req_id, ProfileType::kHeapSampl, options);
  return do_start_prof_end(ret,
                           req_id,
                           ProfileType::kHeapSampl,
                           std::get<HeapSamplingOptions>(options).thread_id);
}

int ZmqAgent::start_heap_sampling_from_js(const nlohmann::json& message) {
  if (exiting_ || status_ == Unconfigured) {
    return UV_ENOTCONN;
  }

  const std::string req_id = utils::generate_unique_id();
  ProfileOptions options = HeapSamplingOptions();
  int ret =
      do_start_prof_init(message, req_id, ProfileType::kHeapSampl, options);
  ScopedExitSignalBlock block_signals;
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  if (exiting_) {
    return UV_ENOTCONN;
  }

  start_profiling_msg_q_.enqueue(
      {ret,
       req_id,
       ProfileType::kHeapSampl,
       std::get<HeapSamplingOptions>(options).thread_id});
  ASSERT_EQ(0, start_profiling_msg_.send());
  return ret;
}

int ZmqAgent::start_heap_snapshot(const json& message,
                                  const std::string& req_id) {
  ProfileOptions options = HeapSnapshotOptions();
  int ret =
      do_start_prof_init(message, req_id, ProfileType::kHeapSnapshot, options);
  return do_start_prof_end(ret,
                           req_id,
                           ProfileType::kHeapSnapshot,
                           std::get<HeapSnapshotOptions>(options).thread_id);
}

int ZmqAgent::start_heap_snapshot_from_js(const nlohmann::json& message) {
  if (exiting_ || status_ == Unconfigured) {
    return UV_ENOTCONN;
  }

  const std::string req_id = utils::generate_unique_id();
  ProfileOptions options = HeapSnapshotOptions();
  int ret =
      do_start_prof_init(message, req_id, ProfileType::kHeapSnapshot, options);
  ScopedExitSignalBlock block_signals;
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  if (exiting_) {
    return UV_ENOTCONN;
  }

  start_profiling_msg_q_.enqueue(
      {ret,
       req_id,
       ProfileType::kHeapSnapshot,
       std::get<HeapSnapshotOptions>(options).thread_id});
  ASSERT_EQ(0, start_profiling_msg_.send());
  return ret;
}

void ZmqAgent::status_command_cb(SharedEnvInst, ZmqAgent* agent) {
  agent->status_cb_(agent->status());
}

void ZmqAgent::status(const Status& st) {
  if (st != status_) {
    status_ = st;
    if (status_cb_) {
      RunCommand(GetMainEnvInst(),
                 CommandType::EventLoop,
                 status_command_cb,
                 this);
    }
  }
}

ZmqAgent::Status ZmqAgent::calculate_status() const {
  if (command_handle_ == nullptr) {
    ASSERT_NULL(data_handle_.get());
    ASSERT_NULL(bulk_handle_.get());
    return Initializing;
  }

  if (data_handle_ && bulk_handle_) {
    if (command_handle_->connected() &&
        data_handle_->connected() &&
        bulk_handle_->connected()) {
      return Ready;
    } else {
      return Buffering;
    }
  }

  return Connecting;
}

// In this funcion we'll update, if needed, the state of the agent.
// If the status transitions to Ready, send info, packages and
// cached metrics
void ZmqAgent::update_state() {
  Status cur_status = status_;
  status(calculate_status());
  if (status_ != Ready) {
    // clear the list of pending metrics requests
    pending_metrics_reqs_.clear();
  }

  Status new_status = status_;
  if (cur_status != new_status) {
    if (new_status == Ready) {
      // send info
      send_info();
      // send packages
      send_packages();
      // send cached metrics
      if (!cached_metrics_.empty()) {
        send_metrics(cached_metrics_);
      }
    }
  }
}


std::string ZmqAgent::get_auth_url() const {
  Mutex::ScopedLock lock(per_process::env_var_mutex);
  size_t init_sz = 256;
  MaybeStackBuffer<char, 256> val;
  int ret = uv_os_getenv(kNSOLID_AUTH_URL, *val, &init_sz);

  if (ret == UV_ENOBUFS) {
    // Buffer is not large enough, reallocate to the updated init_sz
    // and fetch env value again.
    val.AllocateSufficientStorage(init_sz);
    ret = uv_os_getenv(kNSOLID_AUTH_URL, *val, &init_sz);
  }

  if (ret == 0) {
    return std::string(*val, init_sz);
  }

  return NSOLID_AUTH_URL;
}

int ZmqAgent::validate_reconfigure(const json& in, json& out) const {
  std::string message;
  for (auto it = in.begin(); it != in.end(); ++it) {
    const nlohmann::json& val = it.value();
    const std::string& key = it.key();
    if (key == "assetsEnabled") {
      if (!val.is_boolean()) {
        message = "'assetsEnabled' should be a boolean";
        goto send_validation_error;
      }
    } else if (key == "blockedLoopThreshold") {
      if (!val.is_number_unsigned()) {
        message = "'blockedLoopThreshold' should be an unsigned int";
        goto send_validation_error;
      }
    } else if (key == kInterval) {
      if (!val.is_number_unsigned()) {
        message = "'interval' should be an unsigned int";
        goto send_validation_error;
      }
    } else if (key == "pauseMetrics") {
      if (!val.is_boolean()) {
        message = "'pauseMetrics' should be a boolean";
        goto send_validation_error;
      }
    } else if (key == "promiseTracking") {
      if (!val.is_boolean()) {
        message = "'promiseTracking' should be a boolean";
        goto send_validation_error;
      }
    } else if (key == "redactSnapshots") {
      if (!val.is_boolean()) {
        message = "'redactSnapshots' should be a boolean";
        goto send_validation_error;
      }
    } else if (key == "tags") {
      if (!val.is_array()) {
        message = "'tags' should be an array of strings";
        goto send_validation_error;
      }

      for (const auto& el : val) {
        if (!el.is_string()) {
          message = "'tags' should be an array of strings";
          goto send_validation_error;
        }
      }
    } else if (key == "tracingEnabled") {
      if (!val.is_boolean()) {
        message = "'tracingEnabled' should be a boolean";
        goto send_validation_error;
      }
    } else if (key == "tracingModulesBlacklist") {
      if (!val.is_number_unsigned()) {
        message = "'tracingModulesBlacklist' should be an unsigned int";
        goto send_validation_error;
      }
    } else {
      continue;
    }

    out[key] = val;
  }

  return 0;

send_validation_error:
  out = {
    { kMessage, message },
    { kCode, 422 }
  };

  return -1;
}

int ZmqAgent::reconfigure(const nlohmann::json& msg,
                          const std::string& req_id) {
  if (!data_handle_) {
    return UV_ENOTCONN;
  }

  static const json allowed_opts = {"assetsEnabled",
                                    "blockedLoopThreshold",
                                    kInterval,
                                    "pauseMetrics",
                                    "promiseTracking",
                                    "redactSnapshots",
                                    "statsd",
                                    "statsdBucket",
                                    "statsdTags",
                                    "tags",
                                    "tracingEnabled",
                                    "tracingModulesBlacklist"};

  auto reply_config = [&]() {
    const json current = json::parse(GetConfig(), nullptr, false);
    json filtered = json::object();
    for (const auto& key : allowed_opts) {
      const auto it = current.find(key.get<std::string>());
      if (it != current.end()) filtered[it.key()] = it.value();
    }
    return filtered.dump();
  };

  auto it = msg.find("args");
  if (it == msg.end()) {
    return send_command_message(
        kReconfigure, req_id.c_str(), reply_config().c_str());
  }

  if (!it->is_null() && !it->is_object()) {
    send_error_message("invalid command", 400);
    return UV_EINVAL;
  }

  json jargs = *it;
  // args validation
  json out = json::object();
  if (validate_reconfigure(jargs, out) != 0) {
    ZmqCommandError cmd_error { out[kMessage], out[kCode] };
    return send_error_command_message(req_id, kReconfigure, cmd_error);
  }

  UpdateConfig(out.dump());
  return send_command_message(
      kReconfigure, req_id.c_str(), reply_config().c_str());
}

void ZmqAgent::auth() {
  http_client_->auth(auth_url_, saas_, auth_cb, this);
}

void ZmqAgent::handle_auth_response(CURLcode result,
                                    long status,  // NOLINT(runtime/int)
                                    const std::string& body) {
  if (result == CURLE_OK && status == 200) {
    const json keys = json::parse(body, nullptr, false);
    if (keys.is_discarded()) {
      goto error;
    }

    auto it = keys.find("pub");
    if (it == keys.end()) {
      goto error;
    }

    public_key_ = *it;
    it = keys.find("priv");
    if (it == keys.end()) {
      goto error;
    }

    Debug("Valid authentication\n");
    if (auth_retries_ > 0) {
      auth_retries_ = 0;
    }

    private_key_ = *it;

    auto cmd = ZmqCommandHandle::create(*this, config_);
    int ret = std::get<int>(cmd);
    if (ret == 0) {
      command_handle_.reset(std::get<ZmqCommandHandle*>(cmd));
    } else {
      Debug("Error creating ZmqCommandHandle: %d\n", ret);
    }

    return;
  }

error:
  Debug("Error Authenticating. Trying again in %ld ms\n", auth_timer_interval);
  auth_retries_++;
  if (auth_retries_ == MAX_AUTH_RETRIES) {
    fprintf(stderr,
            "N|Solid warning: %s Unable to authenticate, "
            "please verify your network connection!  Continuing to try...\n",
            agent_id_.c_str());
  }

  ASSERT_EQ(0, auth_timer_.start(+[](nsuv::ns_timer*, ZmqAgent* agent) {
    agent->auth();
  }, auth_timer_interval, 0, this));
}

/*static*/
void ZmqAgent::auth_cb(CURLcode result,
                       long status,  // NOLINT(runtime/int)
                       const std::string& body,
                       ZmqAgent* agent) {
  agent->handle_auth_response(result, status, body);
}

int ZmqAgent::reset_command_handle(bool handshake_failed) {
  nsuv::ns_mutex::scoped_lock lock(profile_state_lock_);
  // If the command handle needs to be restarted, restart the rest.
  command_handle_.reset(nullptr);
  data_handle_.reset(nullptr);
  bulk_handle_.reset(nullptr);
  // Remove the 'negotiated' fields as they only made sense with the previous
  // command endpoint.
  config_.erase(kDataNegotiated);
  config_.erase(kBulkNegotiated);
  // Clear saas_
  saas_.clear();

  auto it = config_.find("saas");
  if (it != config_.end()) {
    saas_ = it->get<std::string>();
    auth();
  } else {
    // Setup curve keypair in case connected to a specific N|Solid Console
    // instance and then create the command handle.
    char public_key[41];
    char private_key[41];
    ASSERT_EQ(0, zmq_curve_keypair(public_key, private_key));
    public_key_ = public_key;
    private_key_ = private_key;
    auto cmd = ZmqCommandHandle::create(*this, config_);
    int ret = std::get<int>(cmd);
    if (ret != 0) {
      return ret;
    }

    command_handle_.reset(std::get<ZmqCommandHandle*>(cmd));
  }

  return 0;
}

void ZmqAgent::resize_msg_buffer(int size) {
  msg_up_.reset(new char[size + 1]);
  msg_buf_ = msg_up_.get();
  msg_size_ = size + 1;
}

ZmqCommandHandleRes ZmqCommandHandle::create(ZmqAgent& agent,
                                             const json& config) {
  std::unique_ptr<ZmqCommandHandle> handle(new ZmqCommandHandle(agent));

  int r;
  r = handle->config(config);
  if (r == 0) {
    r = handle->init();
  }

  return std::make_pair(r == 0 ? handle.release(): nullptr, r);
}

const string_vector ZmqCommandHandle::restart_fields(
    {"/pubkey", "/disableIpv6", "/heartbeat", "/command", "/restart"});

ZmqCommandHandle::ZmqCommandHandle(ZmqAgent& agent)
    : ZmqHandle(agent, ZmqHandle::Command),
      poll_(new nsuv::ns_poll()) {}

ZmqCommandHandle::~ZmqCommandHandle() {
  if (poll_->is_active() && !poll_->is_closing()) {
    poll_->close_and_delete();
  }
}

int ZmqCommandHandle::config(const json& configuration) {
  int r;
  r = ZmqHandle::config(configuration);
  if (r != 0) {
    return r;
  }

  // Subscribe to all messages that start with this agent's id
  std::string agent_prefix("id:" + agent_.agent_id());
  r = socket_->setopt(ZMQ_SUBSCRIBE, agent_prefix.c_str(), agent_prefix.size());
  if (r != 0) {
    return r;
  }
  // Subscribe to config messages
  agent_prefix = "configuration-" + agent_.agent_id();
  r = socket_->setopt(ZMQ_SUBSCRIBE, agent_prefix.c_str(), agent_prefix.size());
  if (r != 0) {
    return r;
  }

  r = socket_->setopt(ZMQ_SUBSCRIBE, "broadcast", 9);
  if (r != 0) {
    return r;
  }

  // We subscribe to this saas channel as way to pass the saas token to the ZMQ
  // proxy. It looks like a hack and it's indeed ugly but gets the work done.
  if (!agent_.saas().empty()) {
    agent_prefix = "saas:" + agent_.agent_id() + ":" + agent_.saas();
    r = socket_->setopt(ZMQ_SUBSCRIBE,
                        agent_prefix.c_str(),
                        agent_prefix.size());
  }

  return r;
}

int ZmqCommandHandle::init() {
  int r = poll_->init_socket(agent_.loop(), socket_->fd());
  if (r != 0) {
    return r;
  }

  r = poll_->start(UV_READABLE, handle_poll_cb, &agent_);
  if (r != 0) {
    return r;
  }

  return ZmqHandle::init(agent_.loop());
}

void ZmqCommandHandle::handle_poll_cb(nsuv::ns_poll* poll,
                                      int status,
                                      int events,
                                      ZmqAgent* agent) {
  const ZmqCommandHandle& cmd_handle(*agent->command_handle());
  void* handle = cmd_handle.socket_->handle();
  // Process all messages until empty.  When that happens the zmq_msg_recv
  // call will return EAGAIN triggering a return. ZMQ guarantees this will
  // not happen partially through a multipart message.
  zmq_msg_t msg;
  while (true) {
    int rc;

    std::string complete_payload;
    bool too_large = false;
    int segment_num = 0;

    // Read all parts of a message before processing it.  ZMQ guarantees
    // atomic delivery so all parts will be available immediately.
    do {
      // The msg structure must be initialized by zmq
      rc = zmq_msg_init(&msg);
      ASSERT_EQ(rc, 0);

      while (true) {
        rc = zmq_msg_recv(&msg, handle, ZMQ_DONTWAIT);
        if (rc < 0) {
          int err = zmq_errno();
          ASSERT_EQ(0, zmq_msg_close(&msg));
          if (err == EINTR)
            continue;

          // This means the socket has no more data available and we are
          // finished
          if (err == EAGAIN)
            return;

          Debug("zmq_msg_recv error: %s\n", zmq_strerror(zmq_errno()));
          return;
        }
        break;
      }

      // Append the chunk to the accumulated string, but skip
      // the first segment because that's the subscription
      if (segment_num++) {
        too_large = too_large || zmq_msg_size(&msg) >
                                     4 * 1024 * 1024 - complete_payload.size();
        if (!too_large) {
          complete_payload.append(static_cast<char*>(zmq_msg_data(&msg)),
                                  zmq_msg_size(&msg));
        }
      }

      ASSERT_EQ(0, zmq_msg_close(&msg));
    } while (zmq_msg_more(&msg));

    if (too_large) continue;
    agent->command_handler(complete_payload);
    const auto* current = agent->command_handle();
    if (current == nullptr || current->poll_ != poll) return;
  }
}

ZmqDataHandleRes ZmqDataHandle::create(ZmqAgent& agent,
                                       const json& config) {
  std::unique_ptr<ZmqDataHandle> handle(new ZmqDataHandle(agent));
  int r = handle->config(config);
  if (r == 0) {
    r = handle->init(agent.loop());
  }

  return std::make_pair(r == 0 ? handle.release(): nullptr, r);
}

const string_vector ZmqDataHandle::restart_fields({"/pubkey",
                                                   "/disableIpv6",
                                                   "/heartbeat",
                                                   "/data",
                                                   "/data_negotiated",
                                                   "/HWM"});

ZmqDataHandle::ZmqDataHandle(ZmqAgent& agent)
    : ZmqHandle(agent, ZmqHandle::Data) {}

int ZmqDataHandle::config(const json& configuration) {
  int ret;
  ret = ZmqHandle::config(configuration);
  if (ret != 0) {
    return ret;
  }

  auto it = configuration.find("HWM");
  if (it != configuration.end()) {
    int hwm = *it;
    ret = zmq_setsockopt(socket_->handle(), ZMQ_SNDHWM, &hwm, sizeof(hwm));
    if (ret != 0) {
      return zmq_errno();
    }
  }

  return 0;
}

int ZmqDataHandle::send(const std::string& data) {
  return send(data.c_str(), data.length());
}

int ZmqDataHandle::send(const char* data, size_t size) {
  int r;
  while (true) {
    r = zmq_send(socket_->handle(), data, size, ZMQ_DONTWAIT);
    if (r == -1 && zmq_errno() == EINTR) {
      // yield to avoid this tight loop to block other threads
      std::this_thread::yield();
    } else {
      break;
    }
  }

  Debug("[data] Sent: '%s'. Res: %d\n", data, r);
  return r;
}

ZmqBulkHandleRes ZmqBulkHandle::create(ZmqAgent& agent,
                                       const json& config) {
  std::unique_ptr<ZmqBulkHandle> handle(new ZmqBulkHandle(agent));

  int r;
  r = handle->config(config);
  if (r == 0) {
    r = handle->init();
  }

  return std::make_pair(r == 0 ? handle.release(): nullptr, r);
}

const string_vector ZmqBulkHandle::restart_fields({"/pubkey",
                                                   "/disableIpv6",
                                                   "/heartbeat",
                                                   "/bulk",
                                                   "/bulk_negotiated",
                                                   "/bulkHWM"});

void ZmqBulkHandle::send_data_timer_cb(nsuv::ns_timer*, ZmqBulkHandle* bulk) {
  // keep sending until it fails
  int r;
  do {
    r = bulk->do_send();
  } while (r >= 0);
}

ZmqBulkHandle::ZmqBulkHandle(ZmqAgent& agent)
    : ZmqHandle(agent, ZmqHandle::Bulk),
      timer_(new nsuv::ns_timer()) {}

ZmqBulkHandle::~ZmqBulkHandle() {
  if (timer_->is_active()) {
    if (!timer_->is_closing()) {
      timer_->close_and_delete();
    }
  } else {
    delete timer_;
  }
}

int ZmqBulkHandle::init() {
  int r = timer_->init(agent_.loop());
  if (r != 0) {
    return r;
  }

  r = timer_->start(send_data_timer_cb, 250, 250, this);
  if (r != 0) {
    return r;
  }

  return ZmqHandle::init(agent_.loop());
}

int ZmqBulkHandle::config(const json& configuration) {
  int ret;
  ret = ZmqHandle::config(configuration);
  if (ret != 0) {
    return ret;
  }

  auto it = configuration.find("bulkHWM");
  if (it != configuration.end()) {
    int hwm = *it;
    ret = zmq_setsockopt(socket_->handle(), ZMQ_SNDHWM, &hwm, sizeof(hwm));
    if (ret != 0) {
      return zmq_errno();
    }
  }

  return 0;
}

int ZmqBulkHandle::send(const std::string& envelope,
                        const std::string& payload) {
  data_buffer_.push_back({ envelope, payload });
  return do_send();
}

int ZmqBulkHandle::do_send() {
  int r = -1;
  auto it = data_buffer_.begin();
  if (it == data_buffer_.end()) {
    return UV_ENOENT;
  }

  const std::string& envelope = std::get<0>(*it);
  // First, send the envelope
  while (r == -1) {
    r = zmq_send(socket_->handle(),
                 envelope.c_str(),
                 envelope.length(),
                 ZMQ_SNDMORE | ZMQ_DONTWAIT);
    if (r == -1) {
      if (zmq_errno() == EINTR) {
        // yield to avoid this tight loop to block other threads
        std::this_thread::yield();
      } else {
        return r;
      }
    }
  }

  Debug("[bulk] Sent Envelope: '%s'. Res: %d\n", envelope.c_str(), r);
  r = -1;

  const std::string& payload = std::get<1>(*it);
  while (r == -1) {
    r = zmq_send(socket_->handle(),
                 payload.c_str(),
                 payload.length(),
                 ZMQ_DONTWAIT);
    if (r == -1) {
      if (zmq_errno() == EINTR) {
        // yield to avoid this tight loop to block other threads
        std::this_thread::yield();
      } else {
        return r;
      }
    }
  }

  Debug("[bulk] Sent Payload: '%ld'. Res: %d\n", payload.length(), r);
  data_buffer_.erase(it);
  return r;
}
}  // namespace nsolid
}  // namespace node
