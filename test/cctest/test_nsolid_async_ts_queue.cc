#include "nsolid/async_ts_queue.h"
#include "nsolid/thread_safe.h"
#include "gtest/gtest.h"
#include "node_test_fixture.h"

#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include <vector>
// NOLINTNEXTLINE(build/c++11)
#include <chrono>
// NOLINTNEXTLINE(build/c++11)
#include <condition_variable>
// NOLINTNEXTLINE(build/c++11)
#include <mutex>
// NOLINTNEXTLINE(build/c++11)
#include <thread>

using std::chrono_literals::operator""ms;

using node::nsolid::AsyncTSQueue;
using node::nsolid::TSQueue;

// Test fixture for AsyncTSQueue tests. Only uv_async_send() may be called from
// outside the loop thread, so anything else that touches the loop while it runs
// has to go through RunOnLoop().
class AsyncTSQueueTest : public ::testing::Test {
 protected:
  void SetUp() override {
    CHECK_EQ(0, uv_loop_init(&loop_));
    CHECK_EQ(0, uv_sem_init(&task_done_, 0));
    CHECK_EQ(0, uv_async_init(&loop_, &async_, RunTask));
    async_.data = this;
    loop_thread_ = std::thread([this] { uv_run(&loop_, UV_RUN_DEFAULT); });
  }

  void TearDown() override {
    // Closing the last handle stops the loop thread
    RunOnLoop(
        [this] { uv_close(reinterpret_cast<uv_handle_t*>(&async_), nullptr); });
    loop_thread_.join();
    uv_sem_destroy(&task_done_);
    ASSERT_EQ(0, uv_loop_close(&loop_));
  }

  static void RunTask(uv_async_t* handle) {
    auto* test = static_cast<AsyncTSQueueTest*>(handle->data);
    test->task_();
    uv_sem_post(&test->task_done_);
  }

  // Run fn on the loop thread and wait for it to return. Call it only from the
  // test's main thread.
  template <typename Fn>
  void RunOnLoop(Fn&& fn) {
    task_ = std::forward<Fn>(fn);
    CHECK_EQ(0, uv_async_send(&async_));
    uv_sem_wait(&task_done_);
  }

  // Create a queue on the loop thread. The returned owner also closes it there,
  // and waits for that. Declare it after the locals its callback uses, so no
  // callback can run once they are gone.
  template <typename T, typename... Args>
  auto CreateQueue(Args&&... args) {
    std::shared_ptr<AsyncTSQueue<T>> queue;
    RunOnLoop([&] {
      queue = AsyncTSQueue<T>::create(&loop_, std::forward<Args>(args)...);
    });
    auto close = [this, queue](AsyncTSQueue<T>*) {
      RunOnLoop([&queue] { queue->close(); });
    };
    return std::unique_ptr<AsyncTSQueue<T>, decltype(close)>(queue.get(),
                                                             close);
  }

  uv_loop_t loop_;
  uv_async_t async_;
  std::function<void()> task_;
  uv_sem_t task_done_;
  std::thread loop_thread_;
};

// Test basic queue operations
TEST_F(AsyncTSQueueTest, BasicOperations) {
  std::vector<int> processed_items;
  std::condition_variable cv;
  std::mutex mtx;

  // Create a queue with a callback that stores processed items
  auto queue = CreateQueue<int>([&processed_items, &cv, &mtx](int&& item) {
    std::lock_guard<std::mutex> lock(mtx);
    processed_items.push_back(item);
    cv.notify_one();
  });

  // Enqueue items
  queue->enqueue(1);
  queue->enqueue(2);
  queue->enqueue(3);

  // Wait for all items to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 3; });
  }

  // Verify all items were processed in the correct order
  EXPECT_EQ(processed_items.size(), 3u);
  EXPECT_EQ(processed_items[0], 1);
  EXPECT_EQ(processed_items[1], 2);
  EXPECT_EQ(processed_items[2], 3);
}

// Test enqueuing with different argument types
TEST_F(AsyncTSQueueTest, EnqueueDifferentArgTypes) {
  std::vector<std::string> processed_items;
  std::condition_variable cv;
  std::mutex mtx;

  // Create a queue with a callback that stores processed items
  auto queue = CreateQueue<std::string>(
      [&processed_items, &cv, &mtx](std::string&& item) {
        std::lock_guard<std::mutex> lock(mtx);
        processed_items.push_back(item);
        cv.notify_one();
      });

  // Test copy enqueue
  std::string item1 = "test1";
  queue->enqueue(item1);

  // Test move enqueue
  queue->enqueue(std::string("test2"));

  // Wait for all items to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 2; });
  }

  // Verify items were processed correctly
  EXPECT_EQ(processed_items.size(), 2u);
  EXPECT_EQ(processed_items[0], "test1");
  EXPECT_EQ(processed_items[1], "test2");
}

// // Test callback with additional arguments using reference captures
TEST_F(AsyncTSQueueTest, CallbackWithReferenceCapture) {
  std::vector<std::pair<int, std::string>> processed_items;
  std::string prefix = "Item: ";
  std::condition_variable cv;
  std::mutex mtx;

  // Create a queue with a callback that takes additional arguments
  // Using a reference capture to ensure processed_items is properly updated
  auto queue =
      CreateQueue<int>([&processed_items, &prefix, &cv, &mtx](int&& item) {
        std::lock_guard<std::mutex> lock(mtx);
        processed_items.emplace_back(item, prefix + std::to_string(item));
        cv.notify_one();
      });

  // Enqueue items
  queue->enqueue(10);
  queue->enqueue(20);

  // Wait for all items to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 2; });
  }

  // Verify items were processed with the additional arguments
  EXPECT_EQ(processed_items.size(), 2u);
  EXPECT_EQ(processed_items[0].first, 10);
  EXPECT_EQ(processed_items[0].second, "Item: 10");
  EXPECT_EQ(processed_items[1].first, 20);
  EXPECT_EQ(processed_items[1].second, "Item: 20");
}

// // Test callback with additional arguments using the Args&&... forwarding
TEST_F(AsyncTSQueueTest, CallbackWithForwardedArgs) {
  std::vector<std::pair<int, std::string>> processed_items;
  std::string prefix = "Item: ";
  std::condition_variable cv;
  std::mutex mtx;

  // Create a callback function that takes the item and additional arguments
  auto callback = [&](int&& item,
                     std::vector<std::pair<int, std::string>>& items,
                     const std::string& prefix) {
    std::lock_guard<std::mutex> lock(mtx);
    items.emplace_back(item, prefix + std::to_string(item));
    cv.notify_one();
  };

  // Create a queue with a callback and forward additional arguments
  auto queue =
      CreateQueue<int>(callback,                   // The callback function
                       std::ref(processed_items),  // Reference to vector
                       std::cref(prefix));         // Const reference to string

  // Enqueue items
  queue->enqueue(30);
  queue->enqueue(40);

  // Wait for all items to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 2; });
  }

  // Verify items were processed with the forwarded arguments
  EXPECT_EQ(processed_items.size(), 2u);
  EXPECT_EQ(processed_items[0].first, 30);
  EXPECT_EQ(processed_items[0].second, "Item: 30");
  EXPECT_EQ(processed_items[1].first, 40);
  EXPECT_EQ(processed_items[1].second, "Item: 40");
}

// // Test forwarding different argument types (value, ref, const ref)
TEST_F(AsyncTSQueueTest, ForwardingDifferentArgTypes) {
  struct Result {
    int value;
    std::string text;
    double factor;
  };

  std::vector<Result> results;
  std::string prefix = "Value: ";
  double multiplier = 2.5;
  std::condition_variable cv;
  std::mutex mtx;

  // Callback that uses all three types of arguments
  auto callback = [&](int&& item,
                      std::vector<Result>& results,    // Reference
                      const std::string& prefix,       // Const reference
                      double multiplier) {             // Value
    std::lock_guard<std::mutex> lock(mtx);
    results.push_back({
      item,
      prefix + std::to_string(item),
      item * multiplier
    });
    cv.notify_one();
  };

  // Create queue with the callback and various argument types
  auto queue = CreateQueue<int>(callback,
                                std::ref(results),  // Reference
                                std::cref(prefix),  // Const reference
                                multiplier);        // Value (copied)

  // Enqueue items
  queue->enqueue(5);
  queue->enqueue(10);

  // Wait for all items to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return results.size() == 2; });
  }

  // Verify all argument types were correctly forwarded
  EXPECT_EQ(results.size(), 2u);

  // First result
  EXPECT_EQ(results[0].value, 5);
  EXPECT_EQ(results[0].text, "Value: 5");
  EXPECT_DOUBLE_EQ(results[0].factor, 12.5);  // 5 * 2.5

  // Second result
  EXPECT_EQ(results[1].value, 10);
  EXPECT_EQ(results[1].text, "Value: 10");
  EXPECT_DOUBLE_EQ(results[1].factor, 25.0);  // 10 * 2.5
}

// // Test multiple enqueue operations
TEST_F(AsyncTSQueueTest, MultipleEnqueueOperations) {
  std::vector<int> processed_items;
  std::condition_variable cv;
  std::mutex mtx;

  // Create a queue
  auto queue = CreateQueue<int>([&processed_items, &cv, &mtx](int&& item) {
    std::lock_guard<std::mutex> lock(mtx);
    processed_items.push_back(item);
    cv.notify_one();
  });

  // First batch of items
  queue->enqueue(1);
  queue->enqueue(2);

  // Wait for first batch to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 2; });
  }

  // Verify first batch was processed
  EXPECT_EQ(processed_items.size(), 2u);
  EXPECT_EQ(processed_items[0], 1);
  EXPECT_EQ(processed_items[1], 2);

  // Second batch of items
  queue->enqueue(3);
  queue->enqueue(4);

  // Wait for second batch to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 4; });
  }

  // Verify second batch was also processed
  EXPECT_EQ(processed_items.size(), 4u);
  EXPECT_EQ(processed_items[2], 3);
  EXPECT_EQ(processed_items[3], 4);
}

// // Test batch callback with std::vector<T>&&
TEST_F(AsyncTSQueueTest, BatchCallbackRvalueVector) {
  std::vector<int> batch_processed;
  int call_count = 0;
  std::condition_variable cv;
  std::mutex mtx;
  auto queue = CreateQueue<int>(
      [&batch_processed, &call_count, &cv, &mtx](std::vector<int>&& batch) {
        std::lock_guard<std::mutex> lock(mtx);
        ++call_count;
        batch_processed = std::move(batch);
        cv.notify_one();
      });
  // Enqueue on the loop thread, so the callback can't run in between
  RunOnLoop([&] {
    queue->enqueue(10);
    queue->enqueue(20);
    queue->enqueue(30);
  });
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return call_count == 1; });
  }

  ASSERT_EQ(batch_processed.size(), 3u);
  EXPECT_EQ(batch_processed[0], 10);
  EXPECT_EQ(batch_processed[1], 20);
  EXPECT_EQ(batch_processed[2], 30);
}

// // Test batch callback with extra argument
TEST_F(AsyncTSQueueTest, BatchCallbackWithExtraArg) {
  std::vector<std::string> batch_processed;
  std::string context = "CTX";
  std::condition_variable cv;
  std::mutex mtx;
  auto queue = CreateQueue<std::string>(
      [&batch_processed, &cv, &mtx](std::vector<std::string>&& batch,
                                    const std::string& ctx) {
        std::lock_guard<std::mutex> lock(mtx);
        for (auto& item : batch) batch_processed.push_back(ctx + ":" + item);
        cv.notify_one();
      },
      std::cref(context));
  queue->enqueue("a");
  queue->enqueue("b");
  queue->enqueue("c");
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return batch_processed.size() == 3; });
  }
  ASSERT_EQ(batch_processed.size(), 3u);
  EXPECT_EQ(batch_processed[0], "CTX:a");
  EXPECT_EQ(batch_processed[1], "CTX:b");
  EXPECT_EQ(batch_processed[2], "CTX:c");
}

// // Test batch callback with const std::vector<T>&
TEST_F(AsyncTSQueueTest, BatchCallbackConstVector) {
  std::vector<int> batch_processed;
  std::condition_variable cv;
  std::mutex mtx;
  auto queue = CreateQueue<int>(
      [&batch_processed, &cv, &mtx](const std::vector<int>& batch) {
        std::lock_guard<std::mutex> lock(mtx);
        batch_processed = batch;
        cv.notify_one();
      });
  // Enqueue on the loop thread, so the callback can't run in between
  RunOnLoop([&] {
    queue->enqueue(5);
    queue->enqueue(7);
    queue->enqueue(9);
  });
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return batch_processed.size() == 3; });
  }
  ASSERT_EQ(batch_processed.size(), 3u);
  EXPECT_EQ(batch_processed[0], 5);
  EXPECT_EQ(batch_processed[1], 7);
  EXPECT_EQ(batch_processed[2], 9);
}

// Test with a complex data type
struct TestData {
  int id;
  std::string name;

  bool operator==(const TestData& other) const {
    return id == other.id && name == other.name;
  }
};

TEST_F(AsyncTSQueueTest, ComplexDataType) {
  std::vector<TestData> processed_items;
  std::condition_variable cv;
  std::mutex mtx;

  // Create a queue for the complex data type
  auto queue =
      CreateQueue<TestData>([&processed_items, &cv, &mtx](TestData&& item) {
        std::lock_guard<std::mutex> lock(mtx);
        processed_items.push_back(std::move(item));
        cv.notify_one();
      });

  // Enqueue complex items
  queue->enqueue(TestData{1, "one"});
  queue->enqueue(TestData{2, "two"});

  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 2; });
  }

  // Verify complex items were processed correctly
  EXPECT_EQ(processed_items.size(), 2u);
  EXPECT_EQ(processed_items[0], (TestData{1, "one"}));
  EXPECT_EQ(processed_items[1], (TestData{2, "two"}));
}

// // Test that arguments are properly forwarded to the callback
TEST_F(AsyncTSQueueTest, ArgumentForwarding) {
  std::vector<std::pair<int, std::string>> processed_items;
  std::string prefix = "Item: ";
  std::condition_variable cv;
  std::mutex mtx;

  // Create a callback function that takes the item and additional arguments
  auto callback = [&cv, &mtx, &processed_items](
      int item,
      std::vector<std::pair<int, std::string>>& items,
      const std::string& prefix) {
    std::lock_guard<std::mutex> lock(mtx);
    items.emplace_back(item, prefix + std::to_string(item));
    cv.notify_one();
  };

  // Create a queue with a callback and forward additional arguments
  auto queue =
      CreateQueue<int>(callback,                   // The callback function
                       std::ref(processed_items),  // Reference to vector
                       std::cref(prefix));         // Const reference to string

  // Enqueue items
  queue->enqueue(50);
  queue->enqueue(60);

  // Wait for all items to be processed
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [&] { return processed_items.size() == 2; });
  }

  // Verify items were processed with the forwarded arguments
  EXPECT_EQ(processed_items.size(), 2u);
  EXPECT_EQ(processed_items[0].first, 50);
  EXPECT_EQ(processed_items[0].second, "Item: 50");
  EXPECT_EQ(processed_items[1].first, 60);
  EXPECT_EQ(processed_items[1].second, "Item: 60");
}

TEST_F(AsyncTSQueueTest, BatchingByMinSize) {
  std::vector<int> processed;
  std::mutex mtx;
  std::condition_variable cv;
  int batch_count = 0;
  // min_size=3, max_time=1s
  const node::nsolid::AsyncTSQueueOptions opts{3, 1000};
  auto queue = CreateQueue<int>(opts, [&](std::vector<int>&& batch) {
    std::lock_guard<std::mutex> lk(mtx);
    processed.insert(processed.end(), batch.begin(), batch.end());
    batch_count++;
    cv.notify_one();
  });
  queue->enqueue(1);
  queue->enqueue(2);
  // Should not trigger yet
  {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait_for(lock, 100ms, [&] { return processed.size() == 2; });
  }

  EXPECT_EQ(processed.size(), 0u);

  queue->enqueue(3);
  // Should trigger batch
  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 2000ms, [&] { return processed.size() == 3; });
  }

  EXPECT_EQ(processed.size(), 3u);
  EXPECT_EQ(processed, (std::vector<int>{1, 2, 3}));
  EXPECT_EQ(batch_count, 1);
}

TEST_F(AsyncTSQueueTest, BatchingByMaxTime) {
  std::vector<int> processed;
  std::mutex mtx;
  std::condition_variable cv;
  // min_size=5, max_time=50ms
  const node::nsolid::AsyncTSQueueOptions opts{5, 50};

  auto queue = CreateQueue<int>(opts, [&](std::vector<int>&& batch) {
    std::lock_guard<std::mutex> lk(mtx);
    processed.insert(processed.end(), batch.begin(), batch.end());
    cv.notify_one();
  });

  queue->enqueue(1);
  queue->enqueue(2);

  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 200ms, [&] { return processed.size() == 2; });
  }

  EXPECT_EQ(processed, (std::vector<int>{1, 2}));
}

TEST_F(AsyncTSQueueTest, BatchingBothTriggers) {
  std::vector<int> processed;
  std::mutex mtx;
  std::condition_variable cv;
  int batch_count = 0;
  // min_size=3, max_time=100ms
  const node::nsolid::AsyncTSQueueOptions opts{3, 100};
  auto queue = CreateQueue<int>(opts, [&](std::vector<int>&& batch) {
    std::lock_guard<std::mutex> lk(mtx);
    processed.insert(processed.end(), batch.begin(), batch.end());
    batch_count++;
    cv.notify_one();
  });

  // Enqueue slowly, timer should trigger
  queue->enqueue(1);
  std::this_thread::sleep_for(300ms);
  queue->enqueue(2);
  std::this_thread::sleep_for(300ms);
  queue->enqueue(3);

  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 1000ms, [&] { return processed.size() == 3; });
  }

  EXPECT_EQ(processed.size(), 3u);
  EXPECT_EQ(processed, (std::vector<int>{1, 2, 3}));
  EXPECT_EQ(batch_count, 3);

  // Now enqueue burst, should trigger by min_size
  processed.clear();
  batch_count = 0;
  auto queue2 = CreateQueue<int>(opts, [&](std::vector<int>&& batch) {
    std::lock_guard<std::mutex> lk(mtx);
    processed.insert(processed.end(), batch.begin(), batch.end());
    batch_count++;
    cv.notify_one();
  });

  queue2->enqueue(4);
  queue2->enqueue(5);
  queue2->enqueue(6);
  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 500ms, [&] { return processed.size() == 3; });
  }

  EXPECT_EQ(processed.size(), 3u);
  EXPECT_EQ(processed, (std::vector<int>{4, 5, 6}));
  EXPECT_EQ(batch_count, 1);
}


TEST_F(AsyncTSQueueTest, NoUnboundedTimerWakeupWhenEmpty) {
  std::vector<int> processed;
  std::mutex mtx;
  std::condition_variable cv;
  int call_count = 0;
  // min_size=2, max_time=30ms
  const node::nsolid::AsyncTSQueueOptions opts{2, 30};
  auto queue = CreateQueue<int>(opts, [&](std::vector<int>&& batch) {
    std::lock_guard<std::mutex> lk(mtx);
    processed.insert(processed.end(), batch.begin(), batch.end());
    call_count++;
    cv.notify_one();
  });

  queue->enqueue(1);
  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 500ms, [&] { return processed.size() == 1; });
  }
  EXPECT_EQ(call_count, 1);

  // Wait another timer interval, should not call again
  // (re-arm timer and run loop again to check for spurious wakeups)
  processed.clear();
  call_count = 0;

  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 500ms, [&] { return call_count > 0; });
  }

  EXPECT_EQ(processed.size(), 0);
  EXPECT_EQ(call_count, 0);
}


TEST_F(AsyncTSQueueTest, ThreadSafetyBatching) {
  std::vector<int> processed;
  std::mutex mtx;
  std::condition_variable cv;
  const node::nsolid::AsyncTSQueueOptions opts{10, 500};
  auto queue = CreateQueue<int>(opts, [&](std::vector<int>&& batch) {
    std::lock_guard<std::mutex> lk(mtx);
    processed.insert(processed.end(), batch.begin(), batch.end());
    cv.notify_one();
  });
  std::vector<std::thread> threads;
  for (int i = 0; i < 10; ++i) {
    threads.emplace_back([&, i] { queue->enqueue(i); });
  }
  for (auto& t : threads) t.join();
  // Wait for batch
  {
    std::unique_lock<std::mutex> lk(mtx);
    cv.wait_for(lk, 1000ms, [&] { return processed.size() == 10; });
  }
  EXPECT_EQ(processed.size(), 10u);
  std::sort(processed.begin(), processed.end());
  for (int i = 0; i < 10; ++i) EXPECT_EQ(processed[i], i);
}

// Keep a producer alive past handle closure and loop destruction. Exercise both
// immediate notification and batching (which also owns a timer handle).
TEST(AsyncTSQueueLifecycleTest, CloseWithLiveProducer) {
  for (const auto& opts : {node::nsolid::AsyncTSQueueOptions{},
                           node::nsolid::AsyncTSQueueOptions{2, 1}}) {
    uv_loop_t loop;
    ASSERT_EQ(0, uv_loop_init(&loop));
    auto queue = AsyncTSQueue<int>::create(&loop, opts, [](int&&) {
      FAIL() << "A closed queue must not deliver pending items";
    });
    std::atomic<bool> producing{false};
    std::atomic<bool> closed{false};
    std::atomic<bool> loop_closed{false};
    std::thread producer([queue, &producing, &closed, &loop_closed] {
      EXPECT_GT(queue->enqueue(1), 0u);
      producing.store(true, std::memory_order_release);
      for (int i = 0; i < 1000 && !closed.load(std::memory_order_acquire);
           i++) {
        queue->enqueue(2);
      }
      while (!closed.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      EXPECT_EQ(queue->enqueue(3), 0u);
      while (!loop_closed.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      EXPECT_EQ(queue->enqueue(4), 0u);
      // The last reference is released on this thread after the loop is gone.
    });
    while (!producing.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    queue->close();
    queue->close();
    closed.store(true, std::memory_order_release);
    queue.reset();
    EXPECT_EQ(0, uv_run(&loop, UV_RUN_DEFAULT));
    EXPECT_EQ(0, uv_loop_close(&loop));
    loop_closed.store(true, std::memory_order_release);
    producer.join();
  }
}
