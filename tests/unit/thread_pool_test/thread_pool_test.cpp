// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include "gtest/gtest.h"

#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/cancellation_token.h>
#include <kcenon/thread/core/thread_logger.h>
#include <kcenon/thread/diagnostics/thread_pool_diagnostics.h>
#include <kcenon/thread/interfaces/thread_context.h>
#include <kcenon/thread/metrics/metrics_base.h>
#include <kcenon/thread/metrics/thread_pool_metrics.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <latch>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace kcenon::thread;
using namespace kcenon;

// Static assertions for ARM64 compatibility (Issue #223)
// These compile-time checks verify memory alignment requirements
// that are critical for ARM64 architectures which have stricter
// alignment requirements than x86/x64.

// Verify thread_worker alignment for ARM64 compatibility
static_assert(alignof(thread_worker) >= alignof(void*),
	"thread_worker must be at least pointer-aligned for ARM64");

// Verify job_queue alignment for ARM64 compatibility
static_assert(alignof(job_queue) >= alignof(void*),
	"job_queue must be at least pointer-aligned for ARM64");

// Verify thread_pool alignment for ARM64 compatibility
static_assert(alignof(thread_pool) >= alignof(void*),
	"thread_pool must be at least pointer-aligned for ARM64");

// Verify atomic types meet alignment requirements
static_assert(alignof(std::atomic<bool>) >= 1,
	"std::atomic<bool> alignment must be at least 1");
static_assert(alignof(std::atomic<size_t>) >= alignof(size_t),
	"std::atomic<size_t> alignment must be at least size_t alignment");

TEST(thread_pool_test, enqueue)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());
}

TEST(thread_pool_test, stop)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, stop_immediately)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto stop_result = pool->stop(true);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, stop_no_workers)
{
	auto pool = std::make_shared<thread_pool>();

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, start_and_stop)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, start_and_stop_no_worker)
{
	auto pool = std::make_shared<thread_pool>();

	auto start_result = pool->start();
	EXPECT_TRUE(start_result.is_err());
	EXPECT_EQ(start_result.error().message, "no workers to start");

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, start_and_stop_immediately)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	auto stop_result = pool->stop(true);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, start_and_stop_immediately_no_worker)
{
	auto pool = std::make_shared<thread_pool>();

	auto start_result = pool->start();
	EXPECT_TRUE(start_result.is_err());
	EXPECT_EQ(start_result.error().message, "no workers to start");

	auto stop_result = pool->stop(true);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(thread_pool_test, start_and_one_sec_job_and_stop)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	result = pool->enqueue(std::make_unique<callback_job>(
		[](void) -> kcenon::common::VoidResult
		{
			std::this_thread::sleep_for(std::chrono::seconds(1));

			return kcenon::common::ok();
		},
		"10sec job"));
	EXPECT_FALSE(result.is_err());

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

// Test for Problem 1: enqueue after stop should fail
TEST(thread_pool_test, enqueue_after_stop_should_fail)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	// Stop the pool
	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());

	// Try to enqueue a job after stop - should fail
	auto job = std::make_unique<callback_job>(
		[](void) -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test job");
	result = pool->enqueue(std::move(job));
	EXPECT_TRUE(result.is_err());
	EXPECT_EQ(result.error().code, static_cast<int>(error_code::queue_stopped));
}

// Test for Problem 1: enqueue_batch after stop should fail
TEST(thread_pool_test, enqueue_batch_after_stop_should_fail)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	// Stop the pool
	auto stop_result = pool->stop(true);
	EXPECT_FALSE(stop_result.is_err());

	// Try to enqueue batch of jobs after stop - should fail
	std::vector<std::unique_ptr<job>> jobs;
	jobs.push_back(std::make_unique<callback_job>(
		[](void) -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test job 1"));
	jobs.push_back(std::make_unique<callback_job>(
		[](void) -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test job 2"));

	result = pool->enqueue_batch(std::move(jobs));
	EXPECT_TRUE(result.is_err());
	EXPECT_EQ(result.error().code, static_cast<int>(error_code::queue_stopped));
}

// Test for Problem 2: concurrent stop calls should be safe
TEST(thread_pool_test, concurrent_stop_calls_should_be_safe)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	// Call stop from multiple threads simultaneously
	std::atomic<int> stop_success_count{0};
	std::vector<std::thread> threads;

	for (int i = 0; i < 5; ++i)
	{
		threads.emplace_back([&pool, &stop_success_count]()
		{
			auto stop_result = pool->stop(false);
			// Only one thread should successfully execute stop logic
			// Others should return immediately without error
			if (!stop_result.is_err())
			{
				stop_success_count++;
			}
		});
	}

	for (auto& thread : threads)
	{
		thread.join();
	}

	// All stop calls should succeed (idempotent)
	EXPECT_EQ(stop_success_count.load(), 5);
}

// Test for Problem 2: stop can be called multiple times safely
TEST(thread_pool_test, multiple_stop_calls_are_idempotent)
{
	auto pool = std::make_shared<thread_pool>();

	auto worker = std::make_unique<thread_worker>();
	auto result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	// First stop should succeed
	auto stop_result1 = pool->stop(false);
	EXPECT_FALSE(stop_result1.is_err());

	// Second stop should also succeed (idempotent)
	auto stop_result2 = pool->stop(false);
	EXPECT_FALSE(stop_result2.is_err());

	// Third stop with immediate flag should also succeed
	auto stop_result3 = pool->stop(true);
	EXPECT_FALSE(stop_result3.is_err());
}

// Test for Issue #223: Manual worker creation and batch enqueue on ARM64
// This pattern was reported to crash with SIGILL/SIGSEGV on macOS ARM64
TEST(thread_pool_test, manual_worker_batch_enqueue_arm64)
{
	// Create thread pool
	auto pool = std::make_shared<thread_pool>("test_pool_arm64");

	// Manual worker creation (this pattern was crashing on ARM64)
	thread_context context;
	std::vector<std::unique_ptr<thread_worker>> workers;

	for (size_t i = 0; i < 4; ++i)
	{
		workers.push_back(std::make_unique<thread_worker>(false, context));
	}

	// Enqueue workers to pool - should not crash
	auto result = pool->enqueue_batch(std::move(workers));
	EXPECT_FALSE(result.is_err());

	// Start pool - should not crash
	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	// Submit job - should not crash
	std::atomic<int> counter{0};
	auto job = std::make_unique<callback_job>([&counter]() -> common::VoidResult {
		counter++;
		return common::ok();
	});
	auto submit_result = pool->enqueue(std::move(job));
	EXPECT_TRUE(submit_result.is_ok());

	// Allow job to complete
	std::this_thread::sleep_for(std::chrono::milliseconds(100));

	// Stop pool
	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());

	// Verify job was executed
	EXPECT_EQ(counter.load(), 1);
}

// Test for Issue #223: Multiple manual workers with concurrent job submission
TEST(thread_pool_test, manual_workers_concurrent_job_submission_arm64)
{
	auto pool = std::make_shared<thread_pool>("test_pool_concurrent");

	// Create multiple workers manually
	thread_context context;
	std::vector<std::unique_ptr<thread_worker>> workers;
	const size_t worker_count = 8;

	for (size_t i = 0; i < worker_count; ++i)
	{
		workers.push_back(std::make_unique<thread_worker>(true, context));
	}

	auto result = pool->enqueue_batch(std::move(workers));
	EXPECT_FALSE(result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	// Submit multiple jobs concurrently
	std::atomic<int> counter{0};
	const int job_count = 100;

	for (int i = 0; i < job_count; ++i)
	{
		auto job = std::make_unique<callback_job>([&counter]() -> common::VoidResult {
			counter++;
			return common::ok();
		});
		auto submit_result = pool->enqueue(std::move(job));
		EXPECT_TRUE(submit_result.is_ok());
	}

	// Wait for all jobs to complete
	int timeout_ms = 5000;
	while (counter.load() < job_count && timeout_ms > 0)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		timeout_ms -= 10;
	}

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());

	EXPECT_EQ(counter.load(), job_count);
}

// Test for Issue #223: Worker enqueue one by one vs batch
TEST(thread_pool_test, manual_workers_individual_vs_batch_arm64)
{
	// Test individual enqueue
	{
		auto pool = std::make_shared<thread_pool>("test_individual");
		thread_context context;

		for (size_t i = 0; i < 4; ++i)
		{
			auto worker = std::make_unique<thread_worker>(false, context);
			auto result = pool->enqueue(std::move(worker));
			EXPECT_FALSE(result.is_err());
		}

		auto start_result = pool->start();
		EXPECT_FALSE(start_result.is_err());

		std::atomic<int> counter{0};
		auto job1 = std::make_unique<callback_job>([&counter]() -> common::VoidResult {
			counter++;
			return common::ok();
		});
		pool->enqueue(std::move(job1));

		std::this_thread::sleep_for(std::chrono::milliseconds(100));

		pool->stop(false);
		EXPECT_GE(counter.load(), 1);
	}

	// Test batch enqueue
	{
		auto pool = std::make_shared<thread_pool>("test_batch");
		thread_context context;
		std::vector<std::unique_ptr<thread_worker>> workers;

		for (size_t i = 0; i < 4; ++i)
		{
			workers.push_back(std::make_unique<thread_worker>(false, context));
		}

		auto result = pool->enqueue_batch(std::move(workers));
		EXPECT_FALSE(result.is_err());

		auto start_result = pool->start();
		EXPECT_FALSE(start_result.is_err());

		std::atomic<int> counter{0};
		auto job2 = std::make_unique<callback_job>([&counter]() -> common::VoidResult {
			counter++;
			return common::ok();
		});
		pool->enqueue(std::move(job2));

		std::this_thread::sleep_for(std::chrono::milliseconds(100));

		pool->stop(false);
		EXPECT_GE(counter.load(), 1);
	}
}

TEST(thread_pool_test, EnqueueMetricsWithAndWithoutLatencyCollection)
{
    for (const bool enhanced : {false, true}) {
        SCOPED_TRACE(enhanced);
        thread_pool pool;
        pool.set_enhanced_metrics_enabled(enhanced);
        const auto make_job = [] {
            return std::make_unique<callback_job>([] { return common::ok(); });
        };
        ASSERT_TRUE(pool.enqueue(make_job()).is_ok());
        std::vector<std::unique_ptr<job>> batch;
        batch.push_back(make_job());
        batch.push_back(make_job());
        ASSERT_TRUE(pool.enqueue_batch(std::move(batch)).is_ok());
        const auto basic = pool.metrics().snapshot();
        EXPECT_EQ(basic.tasks_submitted, 3);
        EXPECT_EQ(basic.tasks_enqueued, 3);
        if (enhanced) {
            EXPECT_EQ(pool.enhanced_metrics().enqueue_latency().count(), 3);
            EXPECT_EQ(pool.enhanced_metrics_snapshot().current_queue_depth, 3);
        }
    }
}

// Regression test for Issue #808: verify cache-line padding on hot metrics
// counters and skipping unnecessary fetch_add when duration_ns == 0.
TEST(thread_pool_test, MetricsCacheLineAlignmentAndZeroDuration)
{
    static_assert(alignof(metrics::MetricsBase) >= 64,
        "MetricsBase must be cache-line aligned");
    static_assert(alignof(metrics::ThreadPoolMetrics) >= 64,
        "ThreadPoolMetrics must be cache-line aligned");

    metrics::ThreadPoolMetrics m;
    m.record_submission(2);
    m.record_enqueue(2);
    m.record_execution(0, true);
    m.record_execution(0, false);

    const auto snap = m.snapshot();
    EXPECT_EQ(snap.tasks_submitted, 2);
    EXPECT_EQ(snap.tasks_enqueued, 2);
    EXPECT_EQ(snap.tasks_executed, 1);
    EXPECT_EQ(snap.tasks_failed, 1);
    EXPECT_EQ(snap.total_busy_time_ns, 0);
}

// Regression test for Issue #808: explicit user cancellation tokens must not be
// clobbered by thread_worker, while unconfigured jobs receive the worker token
// (and restarted pools reset cancelled worker tokens).
TEST(thread_pool_test, UserCancellationTokenPreservedByWorker)
{
    class InspectTokenJob final : public job
    {
    public:
        InspectTokenJob(std::atomic<bool>& saw_cancelled,
                        std::atomic<bool>& saw_empty,
                        std::atomic<bool>* wait_for_stop = nullptr,
                        std::atomic<bool>* done_flag = nullptr,
                        std::mutex* done_mutex = nullptr,
                        std::condition_variable* done_cv = nullptr)
            : job("inspect_token_job")
            , saw_cancelled_(saw_cancelled)
            , saw_empty_(saw_empty)
            , wait_for_stop_(wait_for_stop)
            , done_flag_(done_flag)
            , done_mutex_(done_mutex)
            , done_cv_(done_cv)
        {}

        [[nodiscard]] auto do_work() -> common::VoidResult override
        {
            saw_empty_.store(cancellation_token_.is_empty(), std::memory_order_release);
            if (wait_for_stop_ != nullptr)
            {
                wait_for_stop_->store(true, std::memory_order_release);
                while (!cancellation_token_.is_cancelled())
                {
                    std::this_thread::yield();
                }
            }
            saw_cancelled_.store(cancellation_token_.is_cancelled(), std::memory_order_release);
            if (done_flag_ != nullptr && done_mutex_ != nullptr && done_cv_ != nullptr)
            {
                std::lock_guard<std::mutex> lock(*done_mutex_);
                done_flag_->store(true, std::memory_order_release);
                done_cv_->notify_one();
            }
            return common::ok();
        }

    private:
        std::atomic<bool>& saw_cancelled_;
        std::atomic<bool>& saw_empty_;
        std::atomic<bool>* wait_for_stop_;
        std::atomic<bool>* done_flag_;
        std::mutex* done_mutex_;
        std::condition_variable* done_cv_;
    };

    auto pool = std::make_shared<thread_pool>("cancel_preserve_pool");
    ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
    ASSERT_TRUE(pool->start().is_ok());

    // 1. Explicit pre-cancelled user token is preserved by worker
    {
        auto user_token = cancellation_token::create();
        user_token.cancel();

        std::atomic<bool> saw_cancelled{false};
        std::atomic<bool> saw_empty{true};
        std::atomic<bool> done{false};
        std::mutex m;
        std::condition_variable cv;

        auto j = std::make_unique<InspectTokenJob>(
            saw_cancelled, saw_empty, nullptr, &done, &m, &cv);
        j->with_cancellation(user_token);
        ASSERT_TRUE(pool->enqueue(std::move(j)).is_ok());

        std::unique_lock<std::mutex> lock(m);
        cv.wait(lock, [&done]() { return done.load(std::memory_order_acquire); });

        EXPECT_FALSE(saw_empty.load());
        EXPECT_TRUE(saw_cancelled.load());
    }

    // 2. Job without explicit token receives worker token; immediate stop cancels it
    {
        std::atomic<bool> saw_cancelled{false};
        std::atomic<bool> saw_empty{true};
        std::atomic<bool> entered{false};

        auto j = std::make_unique<InspectTokenJob>(saw_cancelled, saw_empty, &entered);
        ASSERT_TRUE(pool->enqueue(std::move(j)).is_ok());

        while (!entered.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        EXPECT_TRUE(pool->stop(true).is_ok());
        EXPECT_FALSE(saw_empty.load());
        EXPECT_TRUE(saw_cancelled.load());
    }
}

// Regression test for Issue #808: verify default thread_worker disables time
// tag by default and skips formatting/log calls when debug logging is off.
TEST(thread_pool_test, LoggingAndTimeTagGating)
{
    class CountingLogger final : public common::interfaces::ILogger
    {
    public:
        explicit CountingLogger(bool debug_enabled)
            : level_(debug_enabled
                ? common::interfaces::log_level::debug
                : common::interfaces::log_level::warning)
        {}

        common::VoidResult log(common::interfaces::log_level level,
                               const std::string& message) override
        {
            (void)message;
            if (is_enabled(level))
            {
                log_calls_.fetch_add(1, std::memory_order_relaxed);
            }
            return common::ok();
        }

        common::VoidResult log(common::interfaces::log_level level,
                               std::string_view message,
                               const common::source_location& loc) override
        {
            (void)message;
            (void)loc;
            if (is_enabled(level))
            {
                log_calls_.fetch_add(1, std::memory_order_relaxed);
            }
            return common::ok();
        }

        common::VoidResult log(const common::interfaces::log_entry& entry) override
        {
            if (is_enabled(entry.level))
            {
                log_calls_.fetch_add(1, std::memory_order_relaxed);
            }
            return common::ok();
        }

        bool is_enabled(common::interfaces::log_level level) const override
        {
            return static_cast<int>(level) >= static_cast<int>(level_.load(std::memory_order_relaxed))
                && level != common::interfaces::log_level::off;
        }

        common::VoidResult set_level(common::interfaces::log_level level) override
        {
            level_.store(level, std::memory_order_relaxed);
            return common::ok();
        }

        common::interfaces::log_level get_level() const override
        {
            return level_.load(std::memory_order_relaxed);
        }

        common::VoidResult flush() override { return common::ok(); }

        [[nodiscard]] int calls() const noexcept
        {
            return log_calls_.load(std::memory_order_relaxed);
        }

    private:
        std::atomic<common::interfaces::log_level> level_;
        std::atomic<int> log_calls_{0};
    };

    // When debug is disabled and default time tag is false, worker skips logs
    // and per-job clock reads (total_busy_time_ns stays 0).
    {
        auto logger = std::make_shared<CountingLogger>(false);
        thread_context ctx(logger, nullptr);
        auto pool = std::make_shared<thread_pool>("quiet_pool", ctx);
        ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>(false, ctx)).is_ok());
        ASSERT_TRUE(pool->start().is_ok());

        std::atomic<int> executed{0};
        for (int i = 0; i < 100; ++i)
        {
            ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>([&executed]() {
                executed.fetch_add(1, std::memory_order_acq_rel);
                return common::ok();
            })).is_ok());
        }
        while (executed.load(std::memory_order_acquire) < 100)
        {
            std::this_thread::yield();
        }
        EXPECT_EQ(pool->metrics().snapshot().total_busy_time_ns, 0u);
        ASSERT_TRUE(pool->stop().is_ok());
        EXPECT_EQ(executed.load(), 100);
        EXPECT_EQ(logger->calls(), 0);
    }

    // When time tag is explicitly enabled, per-job timing is recorded; debug
    // completion logs also trigger unless thread_logger SDOF shutdown was armed.
    {
        auto logger = std::make_shared<CountingLogger>(true);
        thread_context ctx(logger, nullptr);
        auto pool = std::make_shared<thread_pool>("timed_log_pool", ctx);
        ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>(true, ctx)).is_ok());
        ASSERT_TRUE(pool->start().is_ok());

        std::atomic<int> executed{0};
        for (int i = 0; i < 10; ++i)
        {
            ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>([&executed]() {
                std::this_thread::sleep_for(std::chrono::microseconds(50));
                executed.fetch_add(1, std::memory_order_acq_rel);
                return common::ok();
            })).is_ok());
        }
        while (executed.load(std::memory_order_acquire) < 10)
        {
            std::this_thread::yield();
        }
        EXPECT_GT(pool->metrics().snapshot().total_busy_time_ns, 0u);
        ASSERT_TRUE(pool->stop().is_ok());
        EXPECT_EQ(executed.load(), 10);
        if (thread_logger::is_shutting_down())
        {
            EXPECT_EQ(logger->calls(), 0);
        }
        else
        {
            EXPECT_GE(logger->calls(), 10);
        }
    }
}

// Regression test for Issue #808: wake_interval access uses lock-free atomics.
TEST(thread_pool_test, WakeIntervalAtomicConcurrency)
{
    thread_worker worker;
    std::atomic<bool> stop_flag{false};

    std::thread writer([&]() {
        for (int i = 0; i < 5000; ++i)
        {
            if ((i % 2) == 0)
            {
                worker.set_wake_interval(std::chrono::milliseconds(1 + (i % 50)));
            }
            else
            {
                worker.set_wake_interval(std::nullopt);
            }
        }
        stop_flag.store(true, std::memory_order_release);
    });

    std::thread reader([&]() {
        while (!stop_flag.load(std::memory_order_acquire))
        {
            auto val = worker.get_wake_interval();
            if (val.has_value())
            {
                EXPECT_GE(val->count(), 1);
                EXPECT_LE(val->count(), 50);
            }
        }
    });

    writer.join();
    reader.join();
}

TEST(thread_pool_test, NoLostWakeupWithBoundedSpinner)
{
    auto pool = std::make_shared<thread_pool>("spinner_wakeup_test");
    std::vector<std::unique_ptr<thread_worker>> workers;
    workers.reserve(8);
    for (int i = 0; i < 8; ++i)
    {
        workers.push_back(std::make_unique<thread_worker>());
    }
    ASSERT_TRUE(pool->enqueue_batch(std::move(workers)).is_ok());
    ASSERT_TRUE(pool->start().is_ok());

    const std::vector<int> delays_us{0, 1, 5, 20, 50};
    const std::vector<std::size_t> batch_sizes{1, 2, 10, 32};

    std::atomic<std::size_t> completed{0};
    const std::size_t expected = [&]() {
        std::size_t total = delays_us.size() * 5;
        for (const std::size_t bsize : batch_sizes)
        {
            total += 3 * bsize;
        }
        return total;
    }();

    std::mutex done_mutex;
    std::condition_variable done_cv;

    auto record_completion = [&, expected]() -> common::VoidResult {
        const auto done = completed.fetch_add(1, std::memory_order_acq_rel) + 1;
        if (done >= expected)
        {
            std::lock_guard<std::mutex> lock(done_mutex);
            done_cv.notify_all();
        }
        return common::ok();
    };

    for (const int delay_us : delays_us)
    {
        for (int i = 0; i < 5; ++i)
        {
            if (delay_us > 0)
            {
                std::this_thread::sleep_for(std::chrono::microseconds(delay_us));
            }
            ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(record_completion)).is_ok());
        }
    }

    for (int round = 0; round < 3; ++round)
    {
        for (const std::size_t bsize : batch_sizes)
        {
            std::vector<std::unique_ptr<job>> batch;
            batch.reserve(bsize);
            for (std::size_t j = 0; j < bsize; ++j)
            {
                batch.push_back(std::make_unique<callback_job>(record_completion));
            }
            ASSERT_TRUE(pool->enqueue_batch(std::move(batch)).is_ok());
            std::this_thread::sleep_for(std::chrono::microseconds(25));
        }
    }

    {
        std::unique_lock<std::mutex> lock(done_mutex);
        const bool finished = done_cv.wait_for(
            lock, std::chrono::seconds(5),
            [&]() { return completed.load(std::memory_order_acquire) >= expected; });
        EXPECT_TRUE(finished) << "Completed " << completed.load() << " of " << expected;
    }

    EXPECT_TRUE(pool->stop().is_ok());
}

// Regression test for Issue #813: a small batch of N jobs submitted to an N-worker
// pool must be distributed across all N workers in parallel without batch hoarding.
TEST(thread_pool_test, SmallBatchExecutesInParallelNotSerialized)
{
    constexpr std::size_t kWorkers = 4;
    auto pool = std::make_shared<thread_pool>("parallel_batch_test");
    std::vector<std::unique_ptr<thread_worker>> workers;
    workers.reserve(kWorkers);
    for (std::size_t i = 0; i < kWorkers; ++i)
    {
        workers.push_back(std::make_unique<thread_worker>());
    }
    ASSERT_TRUE(pool->enqueue_batch(std::move(workers)).is_ok());
    ASSERT_TRUE(pool->start().is_ok());

    for (int round = 0; round < 5; ++round)
    {
        std::latch sync_point(static_cast<std::ptrdiff_t>(kWorkers));
        std::atomic<std::size_t> finished{0};
        std::mutex done_mutex;
        std::condition_variable done_cv;

        std::vector<std::unique_ptr<job>> batch;
        batch.reserve(kWorkers);
        for (std::size_t i = 0; i < kWorkers; ++i)
        {
            batch.push_back(std::make_unique<callback_job>([&]() -> common::VoidResult {
                // Deadlocks immediately if any worker hoards >1 job from this 4-job batch
                sync_point.arrive_and_wait();
                if (finished.fetch_add(1, std::memory_order_acq_rel) + 1 == kWorkers)
                {
                    std::lock_guard<std::mutex> lock(done_mutex);
                    done_cv.notify_one();
                }
                return common::ok();
            }));
        }
        ASSERT_TRUE(pool->enqueue_batch(std::move(batch)).is_ok());

        std::unique_lock<std::mutex> lock(done_mutex);
        const bool all_done = done_cv.wait_for(
            lock, std::chrono::seconds(2),
            [&]() { return finished.load(std::memory_order_acquire) >= kWorkers; });
        EXPECT_TRUE(all_done) << "Round " << round << " stalled (batch hoarding detected)";
    }

    EXPECT_TRUE(pool->stop().is_ok());
}

// Regression test for Issue #813: individual enqueue() bursts into a sleeping
// pool must chain-wake additional workers without stalling.
TEST(thread_pool_test, SingleEnqueueBurstWakesParallelWorkers)
{
    constexpr std::size_t kWorkers = 4;
    auto pool = std::make_shared<thread_pool>("single_enqueue_chain_test");
    std::vector<std::unique_ptr<thread_worker>> workers;
    workers.reserve(kWorkers);
    for (std::size_t i = 0; i < kWorkers; ++i)
    {
        workers.push_back(std::make_unique<thread_worker>());
    }
    ASSERT_TRUE(pool->enqueue_batch(std::move(workers)).is_ok());
    ASSERT_TRUE(pool->start().is_ok());

    for (int round = 0; round < 5; ++round)
    {
        // Let workers settle into idle sleep before firing a single-enqueue burst.
        std::this_thread::sleep_for(std::chrono::milliseconds(5));

        std::latch sync_point(static_cast<std::ptrdiff_t>(kWorkers));
        std::atomic<std::size_t> finished{0};
        std::mutex done_mutex;
        std::condition_variable done_cv;

        for (std::size_t i = 0; i < kWorkers; ++i)
        {
            ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>([&]() -> common::VoidResult {
                sync_point.arrive_and_wait();
                if (finished.fetch_add(1, std::memory_order_acq_rel) + 1 == kWorkers)
                {
                    std::lock_guard<std::mutex> lock(done_mutex);
                    done_cv.notify_one();
                }
                return common::ok();
            })).is_ok());
        }

        std::unique_lock<std::mutex> lock(done_mutex);
        const bool all_done = done_cv.wait_for(
            lock, std::chrono::seconds(2),
            [&]() { return finished.load(std::memory_order_acquire) >= kWorkers; });
        EXPECT_TRUE(all_done) << "Round " << round << " stalled waiting for chained worker wakeup";
    }

    EXPECT_TRUE(pool->stop().is_ok());
}

// Tests for Issue #814: metrics cache-line packing, burst TLS get_job_queue()
// fallback, lazy diagnostics propagation, and sentinel-CAS inspection stress.
TEST(thread_pool_test, MetricsCacheLinePackingAndAlignment)
{
    static_assert(alignof(metrics::MetricsBase) >= 64);
    static_assert(alignof(metrics::ThreadPoolMetrics) >= 64);
    static_assert(sizeof(metrics::ThreadPoolMetrics) <= 256,
        "ThreadPoolMetrics should stay compactly packed by writer role");
    SUCCEED();
}

TEST(thread_pool_test, JobGetJobQueueFallbackWithinWorkerBurst)
{
    auto pool = std::make_shared<thread_pool>("tls_queue_scope_test");
    ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
    ASSERT_TRUE(pool->start().is_ok());

    std::atomic<bool> queue_matched{false};
    std::mutex done_mutex;
    std::condition_variable done_cv;
    bool done{false};

    class probing_job : public job
    {
    public:
        probing_job(std::shared_ptr<job_queue> expected,
                    std::atomic<bool>& matched,
                    std::mutex& mtx,
                    std::condition_variable& cv,
                    bool& done_flag)
            : job("probing_job")
            , expected_(std::move(expected))
            , matched_(matched)
            , mtx_(mtx)
            , cv_(cv)
            , done_(done_flag)
        {
        }

        auto do_work() -> common::VoidResult override
        {
            matched_.store(get_job_queue().get() == expected_.get(), std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(mtx_);
                done_ = true;
            }
            cv_.notify_one();
            return common::ok();
        }

    private:
        std::shared_ptr<job_queue> expected_;
        std::atomic<bool>& matched_;
        std::mutex& mtx_;
        std::condition_variable& cv_;
        bool& done_;
    };

    auto expected_queue = pool->get_job_queue();
    ASSERT_TRUE(pool->enqueue(
        std::make_unique<probing_job>(expected_queue, queue_matched, done_mutex, done_cv, done)).is_ok());

    {
        std::unique_lock<std::mutex> lock(done_mutex);
        ASSERT_TRUE(done_cv.wait_for(lock, std::chrono::seconds(2), [&]() { return done; }));
    }

    EXPECT_TRUE(queue_matched.load(std::memory_order_acquire));
    EXPECT_TRUE(pool->stop().is_ok());
}

TEST(thread_pool_test, LazyDiagnosticsPropagatesToRunningWorkers)
{
    auto pool = std::make_shared<thread_pool>("lazy_diag_test");
    for (int i = 0; i < 2; ++i)
    {
        ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
    }
    ASSERT_TRUE(pool->start().is_ok());

    // First job runs while diagnostics has not yet been initialized
    std::atomic<int> first_done{0};
    std::mutex m1;
    std::condition_variable cv1;
    ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>([&]() -> common::VoidResult {
        first_done.fetch_add(1, std::memory_order_release);
        std::lock_guard<std::mutex> lock(m1);
        cv1.notify_one();
        return common::ok();
    })).is_ok());
    {
        std::unique_lock<std::mutex> lock(m1);
        ASSERT_TRUE(cv1.wait_for(lock, std::chrono::seconds(2), [&]() {
            return first_done.load(std::memory_order_acquire) == 1;
        }));
    }

    // Now lazily initialize diagnostics and enable tracing while workers are live
    pool->diagnostics().enable_tracing(true, 64);

    std::atomic<int> second_done{0};
    std::mutex m2;
    std::condition_variable cv2;
    ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>([&]() -> common::VoidResult {
        second_done.fetch_add(1, std::memory_order_release);
        std::lock_guard<std::mutex> lock(m2);
        cv2.notify_one();
        return common::ok();
    }, "traced_after_start")).is_ok());
    {
        std::unique_lock<std::mutex> lock(m2);
        ASSERT_TRUE(cv2.wait_for(lock, std::chrono::seconds(2), [&]() {
            return second_done.load(std::memory_order_acquire) == 1;
        }));
    }

    const auto events = pool->diagnostics().get_recent_events(32);
    EXPECT_FALSE(events.empty());

    EXPECT_TRUE(pool->stop().is_ok());
}

TEST(thread_pool_test, ConcurrentJobInfoInspectionUnderLoadIsRaceFree)
{
    auto pool = std::make_shared<thread_pool>("sentinel_inspect_test");
    for (int i = 0; i < 4; ++i)
    {
        ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
    }
    ASSERT_TRUE(pool->start().is_ok());

    std::atomic<bool> stop_inspector{false};
    std::thread inspector([&]() {
        while (!stop_inspector.load(std::memory_order_acquire))
        {
            const auto states = pool->collect_worker_diagnostics();
            EXPECT_EQ(states.size(), 4u);
        }
    });

    constexpr int kJobs = 500;
    std::atomic<int> completed{0};
    std::mutex done_mutex;
    std::condition_variable done_cv;

    for (int i = 0; i < kJobs; ++i)
    {
        ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>([&]() -> common::VoidResult {
            if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 == kJobs)
            {
                std::lock_guard<std::mutex> lock(done_mutex);
                done_cv.notify_one();
            }
            return common::ok();
        })).is_ok());
    }

    {
        std::unique_lock<std::mutex> lock(done_mutex);
        ASSERT_TRUE(done_cv.wait_for(lock, std::chrono::seconds(5), [&]() {
            return completed.load(std::memory_order_acquire) >= kJobs;
        }));
    }

    stop_inspector.store(true, std::memory_order_release);
    inspector.join();
    EXPECT_TRUE(pool->stop().is_ok());
}

TEST(thread_pool_test, ConcurrentLazyDiagnosticsInitIsRaceFree)
{
    auto pool = std::make_shared<thread_pool>("concurrent_diag_init_test");
    for (int i = 0; i < 4; ++i)
    {
        ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
    }
    ASSERT_TRUE(pool->start().is_ok());

    constexpr int kThreads = 8;
    std::latch start_gate(kThreads);
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int i = 0; i < kThreads; ++i)
    {
        threads.emplace_back([&]() {
            start_gate.arrive_and_wait();
            for (int iter = 0; iter < 50; ++iter)
            {
                EXPECT_TRUE(pool->diagnostics().is_healthy());
            }
        });
    }
    for (auto& t : threads)
    {
        t.join();
    }

    EXPECT_TRUE(pool->stop().is_ok());
}
