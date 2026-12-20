/**
 * @file future_promise_test.cpp
 * @brief Unit tests for Future/Promise Integration feature (Issue #377)
 *
 * Tests cover:
 * - submit API (backed by future_job internally)
 * - Batch operations (submit_batch_async, submit_all, submit_any)
 * - when_all/when_any helpers
 * - cancellable_future
 */

#include <gtest/gtest.h>

#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_worker.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/cancellable_future.h>
#include <kcenon/thread/core/future_job.h>
#include <kcenon/thread/core/submit_options.h>
#include <kcenon/thread/utils/when_helpers.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace kcenon::thread::test {

class FuturePromiseTest : public ::testing::Test {
protected:
    void SetUp() override {
        pool_ = std::make_shared<thread_pool>("test_pool");

        // Add workers to the pool
        for (int i = 0; i < 4; ++i) {
            auto worker = std::make_unique<thread_worker>();
            pool_->enqueue(std::move(worker));
        }

        pool_->start();
    }

    void TearDown() override {
        if (pool_) {
            pool_->stop();
        }
    }

    std::shared_ptr<thread_pool> pool_;
};

// ============================================================================
// future_job tests (via submit API)
// ============================================================================

TEST_F(FuturePromiseTest, FutureJobReturnsIntResult) {
    auto future = pool_->submit([]{ return 42; });

    auto result = future.get();
    EXPECT_EQ(result, 42);
}

TEST_F(FuturePromiseTest, FutureJobReturnsStringResult) {
    auto future = pool_->submit([]{ return std::string("hello"); });

    auto result = future.get();
    EXPECT_EQ(result, "hello");
}

TEST_F(FuturePromiseTest, FutureJobHandlesVoidReturn) {
    std::atomic<int> counter{0};

    auto future = pool_->submit([&counter]{
        counter.fetch_add(1);
    });

    future.get();  // Should not throw
    EXPECT_EQ(counter.load(), 1);
}

TEST_F(FuturePromiseTest, FutureJobPropagatesException) {
    auto future = pool_->submit([]() -> int {
        throw std::runtime_error("test error");
    });

    EXPECT_THROW(future.get(), std::runtime_error);
}

// ============================================================================
// submit tests
// ============================================================================

TEST_F(FuturePromiseTest, SubmitReturnsCorrectResult) {
    auto future = pool_->submit([]{ return 100; });
    EXPECT_EQ(future.get(), 100);
}

TEST_F(FuturePromiseTest, SubmitWithNamedJob) {
    auto future = pool_->submit([]{ return 200; }, submit_options::named("named_job"));
    EXPECT_EQ(future.get(), 200);
}

TEST_F(FuturePromiseTest, SubmitMultipleConcurrent) {
    std::vector<std::future<int>> futures;
    for (int i = 0; i < 10; ++i) {
        futures.push_back(pool_->submit([i]{ return i * i; }));
    }

    for (int i = 0; i < 10; ++i) {
        EXPECT_EQ(futures[i].get(), i * i);
    }
}

// ============================================================================
// Batch operation tests
// ============================================================================

TEST_F(FuturePromiseTest, SubmitBatchReturnsFutures) {
    std::vector<std::function<int()>> tasks;
    for (int i = 0; i < 5; ++i) {
        tasks.push_back([i]{ return i + 1; });
    }

    auto futures = pool_->submit(std::move(tasks));

    EXPECT_EQ(futures.size(), 5u);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(futures[i].get(), i + 1);
    }
}

TEST_F(FuturePromiseTest, SubmitWaitAllBlocksAndReturnsResults) {
    std::vector<std::function<int()>> tasks;
    for (int i = 0; i < 5; ++i) {
        tasks.push_back([i]{ return i * 2; });
    }

    auto results = pool_->submit_wait_all(std::move(tasks));

    EXPECT_EQ(results.size(), 5u);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(results[i], i * 2);
    }
}

TEST_F(FuturePromiseTest, SubmitWaitAnyReturnsFirstResult) {
    std::vector<std::function<int()>> tasks;

    // Add a slow task
    tasks.push_back([]{
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return 1;
    });

    // Add a fast task
    tasks.push_back([]{ return 2; });

    auto result = pool_->submit_wait_any(std::move(tasks));

    // Should return quickly (the fast task)
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result.unwrap() == 1 || result.unwrap() == 2);
}

TEST_F(FuturePromiseTest, SubmitWaitAnyReturnsErrorOnEmptyVector) {
    std::vector<std::function<int()>> empty_tasks;
    auto result = pool_->submit_wait_any(std::move(empty_tasks));
    EXPECT_TRUE(result.is_err());
}

// ============================================================================
// when_all tests
// ============================================================================

TEST_F(FuturePromiseTest, WhenAllCombinesMultipleFutures) {
    auto f1 = pool_->submit([]{ return 1; });
    auto f2 = pool_->submit([]{ return 2; });
    auto f3 = pool_->submit([]{ return 3; });

    auto combined = when_all(std::move(f1), std::move(f2), std::move(f3));
    auto [a, b, c] = combined.get();

    EXPECT_EQ(a, 1);
    EXPECT_EQ(b, 2);
    EXPECT_EQ(c, 3);
}

TEST_F(FuturePromiseTest, WhenAllWithDifferentTypes) {
    auto f1 = pool_->submit([]{ return 42; });
    auto f2 = pool_->submit([]{ return std::string("hello"); });

    auto combined = when_all(std::move(f1), std::move(f2));
    auto [num, str] = combined.get();

    EXPECT_EQ(num, 42);
    EXPECT_EQ(str, "hello");
}

// ============================================================================
// when_any tests
// ============================================================================

TEST_F(FuturePromiseTest, WhenAnyReturnsFirstCompleted) {
    std::vector<std::future<int>> futures;

    futures.push_back(pool_->submit([]{
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return 1;
    }));

    futures.push_back(pool_->submit([]{
        return 2;  // Fast
    }));

    auto result = when_any(std::move(futures));
    auto value = result.get();

    EXPECT_TRUE(value == 1 || value == 2);
}

TEST_F(FuturePromiseTest, WhenAnyWithIndexReturnsCorrectIndex) {
    std::vector<std::future<int>> futures;

    futures.push_back(pool_->submit([]{
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return 100;
    }));

    futures.push_back(pool_->submit([]{
        return 200;  // Fast - should complete first
    }));

    auto result = when_any_with_index(std::move(futures));
    auto [idx, value] = result.get();

    // The second task (index 1) should complete first
    // But due to scheduling, either could complete first
    EXPECT_TRUE((idx == 0 && value == 100) || (idx == 1 && value == 200));
}

// ============================================================================
// cancellable_future tests
// ============================================================================

TEST_F(FuturePromiseTest, CancellableFutureBasicUsage) {
    auto token = cancellation_token::create();
    auto future = pool_->submit([]{
        return 42;
    });

    cancellable_future<int> cf(std::move(future), token);
    EXPECT_FALSE(cf.is_cancelled());
    auto result = cf.get();
    ASSERT_TRUE(result.is_ok());
    EXPECT_EQ(result.unwrap(), 42);
}

TEST_F(FuturePromiseTest, CancellableFutureCancel) {
    auto token = cancellation_token::create();
    auto future = pool_->submit([]{
        std::this_thread::sleep_for(std::chrono::seconds(10));
        return 42;
    });

    cancellable_future<int> cf(std::move(future), token);
    cf.cancel();

    EXPECT_TRUE(cf.is_cancelled());
}

TEST_F(FuturePromiseTest, CancellableFutureGetForWithTimeout) {
    auto token = cancellation_token::create();
    auto future = pool_->submit([]{
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        return 42;
    });

    cancellable_future<int> cf(std::move(future), token);

    // Short timeout - should return ok(nullopt)
    auto result = cf.get_for(std::chrono::milliseconds(10));
    ASSERT_TRUE(result.is_ok());
    EXPECT_FALSE(result.unwrap().has_value());
}

TEST_F(FuturePromiseTest, CancellableFutureIsReady) {
    auto token = cancellation_token::create();
    auto future = pool_->submit([]{
        return 42;
    });

    cancellable_future<int> cf(std::move(future), token);

    // Wait for completion
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    EXPECT_TRUE(cf.is_ready());
}

// ============================================================================
// Exception propagation tests
// ============================================================================

TEST_F(FuturePromiseTest, SubmitPropagatesException) {
    auto future = pool_->submit([]() -> int {
        throw std::logic_error("test exception");
    });

    EXPECT_THROW(future.get(), std::logic_error);
}

TEST_F(FuturePromiseTest, WhenAllPropagatesException) {
    auto f1 = pool_->submit([]{ return 1; });
    auto f2 = pool_->submit([]() -> int {
        throw std::runtime_error("error in f2");
    });

    auto combined = when_all(std::move(f1), std::move(f2));
    EXPECT_THROW(combined.get(), std::runtime_error);
}

// Regression test for Issue #808: future_job embeds std::promise<R> directly
// without an extra heap allocation for std::shared_ptr<std::promise<R>>.
TEST_F(FuturePromiseTest, FutureJobDirectPromiseAllModes) {
    // 1. Value return executed through the pool
    {
        auto fj = std::make_unique<future_job<int>>([]() { return 42; }, "int_fj");
        auto fut = fj->get_future();
        ASSERT_TRUE(pool_->enqueue(std::move(fj)).is_ok());
        EXPECT_EQ(fut.get(), 42);
    }

    // 2. Void return executed through the pool
    {
        std::atomic<int> called{0};
        auto fj = std::make_unique<future_job<void>>([&called]() {
            called.fetch_add(1, std::memory_order_relaxed);
        }, "void_fj");
        auto fut = fj->get_future();
        ASSERT_TRUE(pool_->enqueue(std::move(fj)).is_ok());
        EXPECT_NO_THROW(fut.get());
        EXPECT_EQ(called.load(), 1);
    }

    // 3. Move-only return type
    {
        auto fj = std::make_unique<future_job<std::unique_ptr<int>>>([]() {
            return std::make_unique<int>(99);
        }, "move_only_fj");
        auto fut = fj->get_future();
        ASSERT_TRUE(pool_->enqueue(std::move(fj)).is_ok());
        auto val = fut.get();
        ASSERT_NE(val, nullptr);
        EXPECT_EQ(*val, 99);
    }

    // 4. Exception propagation
    {
        auto fj = std::make_unique<future_job<int>>([]() -> int {
            throw std::runtime_error("direct promise boom");
        }, "throw_fj");
        auto fut = fj->get_future();
        ASSERT_TRUE(pool_->enqueue(std::move(fj)).is_ok());
        EXPECT_THROW((void)fut.get(), std::runtime_error);
    }

    // 5. Pre-cancelled token prevents execution and sets future exception
    {
        std::atomic<bool> body_ran{false};
        auto token = cancellation_token::create();
        token.cancel();
        auto fj = std::make_unique<future_job<int>>([&body_ran]() {
            body_ran.store(true, std::memory_order_relaxed);
            return 7;
        }, "cancelled_fj");
        fj->with_cancellation(token);
        auto fut = fj->get_future();
        std::unique_ptr<job> base_job = std::move(fj);
        auto work_res = base_job->do_work();
        EXPECT_TRUE(work_res.is_err());
        EXPECT_FALSE(body_ran.load());
        EXPECT_THROW((void)fut.get(), std::runtime_error);
    }
}

// Regression stress test for Issue #808: submit_wait_any runs via queued jobs
// without spawning detached OS threads per future.
TEST_F(FuturePromiseTest, SubmitWaitAnyStressAndEdgeCases) {
    // Empty input returns invalid_argument error immediately
    {
        std::vector<std::function<int()>> empty_tasks;
        auto res = pool_->submit_wait_any(std::move(empty_tasks));
        EXPECT_TRUE(res.is_err());
    }

    // Move-only return type works in submit_wait_any
    {
        std::vector<std::function<std::unique_ptr<int>()>> tasks;
        for (int i = 1; i <= 4; ++i) {
            tasks.emplace_back([i]() {
                if (i < 4) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
                return std::make_unique<int>(i * 10);
            });
        }
        auto res = pool_->submit_wait_any(std::move(tasks));
        ASSERT_TRUE(res.is_ok());
        ASSERT_NE(res.value(), nullptr);
        EXPECT_GE(*res.value(), 10);
        EXPECT_LE(*res.value(), 40);
    }

    // First completing exception propagates cleanly when tasks throw
    {
        std::vector<std::function<int()>> failing_tasks;
        for (int i = 0; i < 4; ++i) {
            failing_tasks.emplace_back([]() -> int {
                throw std::runtime_error("all failed");
            });
        }
        auto res = pool_->submit_wait_any(std::move(failing_tasks));
        EXPECT_TRUE(res.is_err());
    }

    // Repeated batches stress test (60 * 8 = 480 tasks, zero detached threads)
    for (int round = 0; round < 60; ++round) {
        std::vector<std::function<int()>> tasks;
        tasks.reserve(8);
        for (int i = 0; i < 8; ++i) {
            tasks.emplace_back([round, i]() {
                if (i != (round % 8)) {
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                }
                return i;
            });
        }
        auto res = pool_->submit_wait_any(std::move(tasks));
        ASSERT_TRUE(res.is_ok());
        EXPECT_GE(res.value(), 0);
        EXPECT_LT(res.value(), 8);
    }
}

// Phase P3 (#817): Move-only callables, large captures, batch submit, and inline jobs.
TEST_F(FuturePromiseTest, SubmitMoveOnlyAndLargeCaptureCallable) {
    auto token = std::make_unique<int>(321);
    auto fut1 = pool_->submit([ptr = std::move(token)]() {
        return *ptr + 9;
    });
    EXPECT_EQ(fut1.get(), 330);

    std::array<std::uint64_t, 32> large_capture{}; // 256 bytes (> typical std::function SBO)
    for (std::size_t i = 0; i < large_capture.size(); ++i) {
        large_capture[i] = static_cast<std::uint64_t>(i + 1);
    }
    auto fut2 = pool_->submit([buf = large_capture]() {
        std::uint64_t sum = 0;
        for (auto v : buf) {
            sum += v;
        }
        return sum;
    });
    EXPECT_EQ(fut2.get(), 528u);
}

TEST_F(FuturePromiseTest, SubmitBatchExecutesAllAndHandlesStoppedPool) {
    std::vector<std::function<int()>> tasks;
    tasks.reserve(16);
    for (int i = 0; i < 16; ++i) {
        tasks.emplace_back([i]() { return i * 2; });
    }

    auto futures = pool_->submit(std::move(tasks));
    ASSERT_EQ(futures.size(), 16u);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(futures[static_cast<std::size_t>(i)].get(), i * 2);
    }

    ASSERT_TRUE(pool_->stop().is_ok());

    std::vector<std::function<int()>> stopped_tasks;
    stopped_tasks.emplace_back([]() { return 1; });
    stopped_tasks.emplace_back([]() { return 2; });
    auto failed_futures = pool_->submit(std::move(stopped_tasks));
    ASSERT_EQ(failed_futures.size(), 2u);
    EXPECT_THROW((void)failed_futures[0].get(), std::runtime_error);
    EXPECT_THROW((void)failed_futures[1].get(), std::runtime_error);
}

TEST_F(FuturePromiseTest, MakeCallableJobInlineAndCallbackJobSize) {
    // Variant storage eliminates one std::function member in callback_job.
    EXPECT_LE(sizeof(callback_job),
              sizeof(job) + sizeof(std::function<common::VoidResult(void)>) + 32);

    std::atomic<int> count{0};
    auto ptr = std::make_unique<int>(40);

    auto j1 = make_callable_job([p = std::move(ptr), &count]() {
        count.fetch_add(*p, std::memory_order_relaxed);
    });
    ASSERT_TRUE(j1->do_work().is_ok());
    EXPECT_EQ(count.load(), 40);

    auto j2 = make_callable_job([&count]() -> common::VoidResult {
        count.fetch_add(2, std::memory_order_relaxed);
        return common::ok();
    });
    ASSERT_TRUE(j2->do_work().is_ok());
    EXPECT_EQ(count.load(), 42);
}

} // namespace kcenon::thread::test
