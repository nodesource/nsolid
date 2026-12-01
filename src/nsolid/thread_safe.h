#ifndef SRC_NSOLID_THREAD_SAFE_H_
#define SRC_NSOLID_THREAD_SAFE_H_

#if defined(NODE_WANT_INTERNALS) && NODE_WANT_INTERNALS

#include "../../deps/nsuv/include/nsuv-inl.h"
#include "spinlock.h"
#include "util.h"

#include <algorithm>
#include <functional>
#include <list>
#include <memory>
#include <queue>
#include <type_traits>

#ifdef __POSIX__
#include <pthread.h>
#include <signal.h>
#endif

/* NSOLID_WUR -> NSOLID_WARN_UNUSED_RESULT */
#if defined(_MSC_VER) && (_MSC_VER >= 1700)
#  define NSOLID_WUR _Check_return_
#elif defined(__clang__) && __has_attribute(warn_unused_result)
#  define NSOLID_WUR __attribute__((warn_unused_result))
#elif defined(__GNUC__) && !__INTEL_COMPILER &&                                \
    (__GNUC__ > 4 || (__GNUC__ == 4 && __GNUC_MINOR__ > 0))
#  define NSOLID_WUR __attribute__((warn_unused_result))
#else
#  define NSOLID_WUR /* NOT SUPPORTED */
#endif


namespace node {
namespace nsolid {

// Exit hooks can join a thread waiting for a lock held by the signal receiver.
class ScopedExitSignalBlock {
 public:
  ScopedExitSignalBlock() {
#ifdef __POSIX__
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGHUP);
    CHECK_EQ(0, pthread_sigmask(SIG_BLOCK, &signals, &previous_));
#endif
  }
  ~ScopedExitSignalBlock() {
#ifdef __POSIX__
    CHECK_EQ(0, pthread_sigmask(SIG_SETMASK, &previous_, nullptr));
#endif
  }
  ScopedExitSignalBlock(const ScopedExitSignalBlock&) = delete;
  ScopedExitSignalBlock& operator=(const ScopedExitSignalBlock&) = delete;

 private:
#ifdef __POSIX__
  sigset_t previous_;
#endif
};

template <typename DataType>
struct TSQueue {
  inline size_t enqueue(const DataType& data) {
    Spinlock::ScopedLock lock(lock_);
    queue_.push(data);
    return queue_.size();
  }
  inline size_t enqueue(DataType&& data) {
    Spinlock::ScopedLock lock(lock_);
    queue_.push(std::move(data));
    return queue_.size();
  }
  // Like enqueue(), unless max_size items are queued already: then it returns
  // 0 and leaves data alone.
  inline size_t enqueue_bounded(DataType&& data, size_t max_size) {
    Spinlock::ScopedLock lock(lock_);
    if (queue_.size() >= max_size) return 0;
    queue_.push(std::move(data));
    return queue_.size();
  }
  // NOLINTNEXTLINE(runtime/references)
  NSOLID_WUR inline bool dequeue(DataType& data) {
    Spinlock::ScopedLock lock(lock_);
    if (queue_.empty())
      return false;
    data = std::move(queue_.front());
    queue_.pop();
    return true;
  }
  // NOLINTNEXTLINE(runtime/references)
  NSOLID_WUR inline bool dequeue(DataType& data, size_t& size) {
    Spinlock::ScopedLock lock(lock_);
    if (queue_.empty())
      return false;
    data = std::move(queue_.front());
    queue_.pop();
    size = queue_.size();
    return true;
  }
  inline bool empty() {
    Spinlock::ScopedLock lock(lock_);
    return queue_.empty();
  }
  inline size_t size() {
    Spinlock::ScopedLock lock(lock_);
    return queue_.size();
  }
  inline void swap(std::queue<DataType>& other) {
    Spinlock::ScopedLock lock(lock_);
    queue_.swap(other);
  }

 private:
  std::queue<DataType> queue_;
  Spinlock lock_;
};


template <typename DataType>
struct TSQueue<DataType*> {
  inline size_t enqueue(DataType* data) {
    Spinlock::ScopedLock lock(lock_);
    queue_.push(data);
    return queue_.size();
  }
  NSOLID_WUR inline bool dequeue(DataType** data) {
    Spinlock::ScopedLock lock(lock_);
    if (queue_.empty()) {
      return false;
    }
    *data = queue_.front();
    queue_.pop();
    return true;
  }
  // NOLINTNEXTLINE(runtime/references)
  NSOLID_WUR inline bool dequeue(DataType** data, size_t& size) {
    Spinlock::ScopedLock lock(lock_);
    if (queue_.empty()) {
      return false;
    }
    *data = queue_.front();
    queue_.pop();
    size = queue_.size();
    return true;
  }
  inline bool empty() {
    Spinlock::ScopedLock lock(lock_);
    return queue_.empty();
  }
  inline size_t size() {
    Spinlock::ScopedLock lock(lock_);
    return queue_.size();
  }
  inline void swap(std::queue<DataType*>& other) {
    Spinlock::ScopedLock lock(lock_);
    queue_.swap(other);
  }

 private:
  std::queue<DataType*> queue_;
  Spinlock lock_;
};


template <typename DataType>
struct TSList {
  using iterator = typename std::list<DataType>::iterator;
  TSList() {
    int r = lock_.init(true);
    if (r != 0)
      abort();
  }
  inline iterator push_back(const DataType& data) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    list_.push_back(data);
    return --list_.end();
  }
  inline iterator push_back(DataType&& data) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    list_.push_back(std::move(data));
    return --list_.end();
  }
  template <typename Match>
  inline bool replace_if(Match match, DataType&& data) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    for (auto it = list_.begin(); it != list_.end(); ++it) {
      if (!match(*it))
        continue;
      *it = std::move(data);
      return true;
    }
    list_.push_back(std::move(data));
    return false;
  }
  // fn takes (const DataType&) or (const DataType&, size_t), the size being
  // the list size.
  template <typename Fn>
  inline void for_each(Fn&& fn) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    if constexpr (std::is_invocable_v<Fn&, const DataType&, size_t>) {
      size_t current_size = list_.size();
      for (const auto& item : list_) {
        std::invoke(fn, item, size_t{current_size});
      }
    } else {
      for (const auto& item : list_) {
        std::invoke(fn, item);
      }
    }
  }
  inline size_t erase(iterator it) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    list_.erase(it);
    return list_.size();
  }
  inline size_t size() {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    return list_.size();
  }

 private:
  std::list<DataType> list_;
  nsuv::ns_mutex lock_;
};


template <typename DataType>
struct TSList<DataType*> {
  using iterator = typename std::list<DataType*>::iterator;
  TSList() {
    int r = lock_.init(true);
    if (r != 0)
      abort();
  }
  inline iterator push_back(DataType* data) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    list_.push_back(data);
    return --list_.end();
  }
  // fn takes (DataType*) or (DataType*, size_t), the size being the list
  // size.
  template <typename Fn>
  inline void for_each(Fn&& fn) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    if constexpr (std::is_invocable_v<Fn&, DataType*, size_t>) {
      size_t current_size = list_.size();
      for (DataType* item : list_) {
        std::invoke(fn, static_cast<DataType*>(item), size_t{current_size});
      }
    } else {
      for (DataType* item : list_) {
        std::invoke(fn, static_cast<DataType*>(item));
      }
    }
  }
  inline size_t erase(iterator it) {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    list_.erase(it);
    return list_.size();
  }
  inline size_t size() {
    nsuv::ns_mutex::scoped_lock lock(lock_);
    return list_.size();
  }

 private:
  std::list<DataType*> list_;
  nsuv::ns_mutex lock_;
};

}  // namespace nsolid
}  // namespace node

#undef NSOLID_WUR

#endif  // defined(NODE_WANT_INTERNALS) && NODE_WANT_INTERNALS

#endif  // SRC_NSOLID_THREAD_SAFE_H_
