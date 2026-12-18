#include <limits>

#include "gtest/gtest.h"
#include "nsolid/nsolid_util.h"

using node::nsolid::utils::ring_buffer;
using node::nsolid::utils::RingBuffer;

TEST(RingBufferTest, Percentile) {
  ring_buffer buffer(1000);
  EXPECT_EQ(buffer.percentile(0.5), 0);
  buffer.push_back(1600);
  EXPECT_EQ(buffer.percentile(0.5), 1600);
  EXPECT_EQ(buffer.percentile(0.99), 1600);
  buffer.push_back(1200);
  buffer.push_back(1400);
  EXPECT_EQ(buffer.percentile(0), 1200);
  EXPECT_EQ(buffer.percentile(0.5), 1400);
  EXPECT_EQ(buffer.percentile(0.99), 1600);
  EXPECT_EQ(buffer.percentile(1), 1600);
  EXPECT_EQ(buffer.percentile(-0.1), 0);
  EXPECT_EQ(buffer.percentile(1.1), 0);
  EXPECT_EQ(buffer.percentile(std::numeric_limits<double>::quiet_NaN()), 0);
}

TEST(RingBufferTest, PercentilePreservesEvictionOrder) {
  ring_buffer buffer(3);
  buffer.push_back(30);
  buffer.push_back(10);
  buffer.push_back(20);
  EXPECT_EQ(buffer.percentile(0.5), 20);
  EXPECT_EQ(buffer.percentile(0.99), 30);
  buffer.push_back(40);
  EXPECT_EQ(buffer.percentile(0.5), 20);
  EXPECT_EQ(buffer.percentile(0.99), 40);
  buffer.push_back(50);
  EXPECT_EQ(buffer.percentile(0.5), 40);
  EXPECT_EQ(buffer.percentile(0.99), 50);
  buffer.push_back(60);
  EXPECT_EQ(buffer.percentile(0.5), 50);
  EXPECT_EQ(buffer.percentile(0.99), 60);
}

TEST(RingBufferTest, Basic) {
  // Create a buffer of size 3.
  RingBuffer<int> buffer(3);

  // Test that the buffer is initially empty.
  EXPECT_TRUE(buffer.empty());

  // Push some elements into the buffer.
  buffer.push(1);
  buffer.push(2);
  buffer.push(3);

  // Test that the buffer is not empty.
  EXPECT_FALSE(buffer.empty());

  // Test that the front of the buffer is the first element pushed.
  EXPECT_EQ(buffer.front(), 1);

  // Pop an element and test that the front of the buffer is the second element
  // pushed.
  buffer.pop();
  EXPECT_EQ(buffer.front(), 2);

  // Push another element and test that the front of the buffer is still the
  // second element pushed.
  buffer.push(4);
  EXPECT_EQ(buffer.front(), 2);

  // Push another element. This should cause the second element to be popped
  // (since the buffer size is 3), so the front of the buffer should now be the
  // third element pushed.
  buffer.push(5);
  EXPECT_EQ(buffer.front(), 3);
}
