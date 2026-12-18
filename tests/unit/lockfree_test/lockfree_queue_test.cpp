/*****************************************************************************
SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Copyright (c) 2024, 🍀☀🌕🌥 🌊
All rights reserved.
*****************************************************************************/

#include <gtest/gtest.h>
#include <kcenon/thread/concurrent/concurrent_queue.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace kcenon::thread::detail;
using namespace std::chrono_literals;

class ConcurrentQueueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

// =============================================================================
// Basic Operations
// =============================================================================

TEST_F(ConcurrentQueueTest, DefaultConstruction) {
    concurrent_queue<int> queue;
    EXPECT_TRUE(queue.empty());
    EXPECT_EQ(queue.size(), 0);
    EXPECT_FALSE(queue.is_shutdown());
}

TEST_F(ConcurrentQueueTest, EnqueueDequeue) {
    concurrent_queue<int> queue;

    queue.enqueue(42);
    EXPECT_FALSE(queue.empty());
    EXPECT_EQ(queue.size(), 1);

    auto value = queue.try_dequeue();
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 42);
    EXPECT_TRUE(queue.empty());
}

TEST_F(ConcurrentQueueTest, MultipleEnqueueDequeue) {
    concurrent_queue<int> queue;

    for (int i = 0; i < 100; ++i) {
        queue.enqueue(i);
    }
    EXPECT_EQ(queue.size(), 100);

    for (int i = 0; i < 100; ++i) {
        auto value = queue.try_dequeue();
        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(*value, i);
    }
    EXPECT_TRUE(queue.empty());
}

TEST_F(ConcurrentQueueTest, TryDequeueEmpty) {
    concurrent_queue<int> queue;

    auto value = queue.try_dequeue();
    EXPECT_FALSE(value.has_value());
}

TEST_F(ConcurrentQueueTest, StringType) {
    concurrent_queue<std::string> queue;

    queue.enqueue("hello");
    queue.enqueue("world");

    auto v1 = queue.try_dequeue();
    ASSERT_TRUE(v1.has_value());
    EXPECT_EQ(*v1, "hello");

    auto v2 = queue.try_dequeue();
    ASSERT_TRUE(v2.has_value());
    EXPECT_EQ(*v2, "world");
}

TEST_F(ConcurrentQueueTest, MoveOnlyType) {
    concurrent_queue<std::unique_ptr<int>> queue;

    queue.enqueue(std::make_unique<int>(42));

    auto value = queue.try_dequeue();
    ASSERT_TRUE(value.has_value());
    ASSERT_NE(*value, nullptr);
    EXPECT_EQ(**value, 42);
}

// =============================================================================
// Blocking Wait
// =============================================================================

TEST_F(ConcurrentQueueTest, WaitDequeueTimeout) {
    concurrent_queue<int> queue;

    auto start = std::chrono::steady_clock::now();
    auto value = queue.wait_dequeue(50ms);
    auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_FALSE(value.has_value());
    EXPECT_GE(elapsed, 40ms);  // Allow some tolerance
}

TEST_F(ConcurrentQueueTest, WaitDequeueSuccess) {
    concurrent_queue<int> queue;

    std::thread producer([&queue]() {
        std::this_thread::sleep_for(10ms);
        queue.enqueue(42);
    });

    auto value = queue.wait_dequeue(1s);
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 42);

    producer.join();
}

TEST_F(ConcurrentQueueTest, ShutdownWakesWaiters) {
    concurrent_queue<int> queue;

    std::atomic<bool> received{false};
    std::thread consumer([&]() {
        auto value = queue.wait_dequeue(10s);
        received = true;
        EXPECT_FALSE(value.has_value());  // Shutdown returns nullopt
    });

    std::this_thread::sleep_for(10ms);
    queue.shutdown();

    consumer.join();
    EXPECT_TRUE(received);
    EXPECT_TRUE(queue.is_shutdown());
}

// =============================================================================
// Concurrent Access
// =============================================================================

namespace {

struct publication_payload {
    int producer;
    int sequence;
    std::uint64_t checksum;
    std::string text;

    publication_payload(int producer_id, int sequence_id)
        : producer(producer_id)
        , sequence(sequence_id)
        , checksum((static_cast<std::uint64_t>(producer_id) << 32U) ^
                   static_cast<std::uint64_t>(sequence_id))
        , text(std::to_string(producer_id) + ":" + std::to_string(sequence_id) +
               std::string(128, 'x')) {}
};

void expect_payload(const publication_payload& value, int producer, int sequence) {
    const publication_payload expected(producer, sequence);
    EXPECT_EQ(value.producer, expected.producer);
    EXPECT_EQ(value.sequence, expected.sequence);
    EXPECT_EQ(value.checksum, expected.checksum);
    EXPECT_EQ(value.text, expected.text);
}

}  // namespace

TEST_F(ConcurrentQueueTest, PublishesPayloadAcrossEmptyTransitions) {
    concurrent_queue<publication_payload> queue;
    constexpr int count = 1000;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    std::atomic<bool> start{false};
    std::atomic<int> acknowledged{0};
    std::vector<publication_payload> received;
    received.reserve(count);
    int empty_transitions = 0;

    std::thread consumer([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        while (received.size() < count && std::chrono::steady_clock::now() < deadline) {
            if (auto value = queue.try_dequeue()) {
                received.push_back(std::move(*value));
                if (!queue.try_dequeue()) {
                    ++empty_transitions;
                }
                // Only consumer -> producer synchronization: the next payload
                // is constructed AFTER this acknowledgement. Its publication
                // must still come from the queue's next link, not this flag.
                acknowledged.store(static_cast<int>(received.size()), std::memory_order_release);
            } else {
                std::this_thread::yield();
            }
        }
    });
    std::thread producer([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (int i = 0; i < count; ++i) {
            while (acknowledged.load(std::memory_order_acquire) != i) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    return;
                }
                std::this_thread::yield();
            }
            queue.enqueue(publication_payload{0, i});
        }
    });

    start.store(true, std::memory_order_release);
    producer.join();
    consumer.join();

    ASSERT_EQ(received.size(), count);
    EXPECT_EQ(empty_transitions, count);
    for (int i = 0; i < count; ++i) {
        expect_payload(received.at(i), 0, i);
    }
    EXPECT_EQ(queue.size(), 0);
    EXPECT_TRUE(queue.empty());
}

TEST_F(ConcurrentQueueTest, PublishesPayloadExactlyOnceWithMultipleProducersAndConsumers) {
    concurrent_queue<publication_payload> queue;
    constexpr int producers = 4;
    constexpr int consumers = 4;
    constexpr int per_producer = 1000;
    constexpr int total = producers * per_producer;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    std::atomic<bool> start{false};
    std::atomic<int> consumed{0};
    std::vector<std::vector<publication_payload>> received(consumers);
    std::vector<std::thread> threads;
    threads.reserve(producers + consumers);

    for (int c = 0; c < consumers; ++c) {
        threads.emplace_back([&, c] {
            auto& values = received.at(c);
            values.reserve(total);
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            // A relaxed counter bounds the work without publishing producer
            // data. Do not gate dequeue on size(), empty(), or producer flags.
            while (consumed.load(std::memory_order_relaxed) < total &&
                   std::chrono::steady_clock::now() < deadline) {
                if (auto value = queue.try_dequeue()) {
                    values.push_back(std::move(*value));
                    consumed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }
    for (int p = 0; p < producers; ++p) {
        threads.emplace_back([&, p] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (int i = 0; i < per_producer; ++i) {
                queue.enqueue(publication_payload{p, i});
            }
        });
    }

    start.store(true, std::memory_order_release);
    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(consumed.load(), total);
    std::vector<int> seen(total, 0);
    for (const auto& values : received) {
        for (const auto& value : values) {
            ASSERT_GE(value.producer, 0);
            ASSERT_LT(value.producer, producers);
            ASSERT_GE(value.sequence, 0);
            ASSERT_LT(value.sequence, per_producer);
            ++seen.at((value.producer * per_producer) + value.sequence);
            expect_payload(value, value.producer, value.sequence);
        }
    }
    for (int id = 0; id < total; ++id) {
        EXPECT_EQ(seen.at(id), 1) << "Payload ID " << id;
    }
    EXPECT_EQ(queue.size(), 0);
    EXPECT_TRUE(queue.empty());
}

TEST_F(ConcurrentQueueTest, SingleProducerSingleConsumer) {
    concurrent_queue<int> queue;
    const int count = 10000;

    std::thread producer([&]() {
        for (int i = 0; i < count; ++i) {
            queue.enqueue(i);
        }
    });

    std::vector<int> received;
    received.reserve(count);

    std::thread consumer([&]() {
        while (received.size() < count) {
            if (auto value = queue.try_dequeue()) {
                received.push_back(*value);
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();

    ASSERT_EQ(received.size(), count);
    for (int i = 0; i < count; ++i) {
        EXPECT_EQ(received[i], i);
    }
}

TEST_F(ConcurrentQueueTest, MultipleProducersSingleConsumer) {
    concurrent_queue<int> queue;
    const int producers = 4;
    const int per_producer = 1000;
    const int total = producers * per_producer;

    std::vector<std::thread> producer_threads;
    for (int p = 0; p < producers; ++p) {
        producer_threads.emplace_back([&queue, p, per_producer]() {
            for (int i = 0; i < per_producer; ++i) {
                queue.enqueue(p * per_producer + i);
            }
        });
    }

    std::atomic<int> received_count{0};
    std::thread consumer([&]() {
        while (received_count < total) {
            if (auto value = queue.try_dequeue()) {
                received_count++;
            } else {
                std::this_thread::yield();
            }
        }
    });

    for (auto& t : producer_threads) {
        t.join();
    }
    consumer.join();

    EXPECT_EQ(received_count.load(), total);
    EXPECT_TRUE(queue.empty());
}

TEST_F(ConcurrentQueueTest, MultipleProducersMultipleConsumers) {
    concurrent_queue<int> queue;
    const int producers = 4;
    const int consumers = 4;
    const int per_producer = 1000;
    const int total = producers * per_producer;

    std::atomic<int> produced{0};
    std::atomic<int> consumed{0};

    std::vector<std::thread> producer_threads;
    for (int p = 0; p < producers; ++p) {
        producer_threads.emplace_back([&]() {
            for (int i = 0; i < per_producer; ++i) {
                queue.enqueue(i);
                produced++;
            }
        });
    }

    std::atomic<bool> done{false};
    std::vector<std::thread> consumer_threads;
    for (int c = 0; c < consumers; ++c) {
        consumer_threads.emplace_back([&]() {
            while (!done || !queue.empty()) {
                if (auto value = queue.try_dequeue()) {
                    consumed++;
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& t : producer_threads) {
        t.join();
    }

    // Signal consumers that production is done
    done = true;

    for (auto& t : consumer_threads) {
        t.join();
    }

    EXPECT_EQ(produced.load(), total);
    EXPECT_EQ(consumed.load(), total);
    EXPECT_TRUE(queue.empty());
}

// =============================================================================
// Stress Test
// =============================================================================

TEST_F(ConcurrentQueueTest, StressTest) {
    concurrent_queue<int> queue;
    const int threads = 8;
    const int operations = 5000;

    std::atomic<int> enqueued{0};
    std::atomic<int> dequeued{0};

    std::vector<std::thread> worker_threads;
    for (int t = 0; t < threads; ++t) {
        worker_threads.emplace_back([&, t]() {
            for (int i = 0; i < operations; ++i) {
                if (i % 2 == t % 2) {
                    queue.enqueue(i);
                    enqueued++;
                } else {
                    if (queue.try_dequeue()) {
                        dequeued++;
                    }
                }
            }
        });
    }

    for (auto& t : worker_threads) {
        t.join();
    }

    // Drain remaining items
    while (queue.try_dequeue()) {
        dequeued++;
    }

    EXPECT_EQ(enqueued.load(), dequeued.load());
    EXPECT_TRUE(queue.empty());
}
