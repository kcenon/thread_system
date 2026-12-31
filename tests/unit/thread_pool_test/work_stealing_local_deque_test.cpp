// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file work_stealing_local_deque_test.cpp
 * @brief Unit tests for local_deque work-stealing wiring, nested fan-out, cross-pool
 *        isolation, and leak-free shutdown.
 */

#include "gtest/gtest.h"

#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_pool_builder.h>
#include <kcenon/thread/core/thread_worker.h>
#include <kcenon/thread/pool_policies/work_stealing_pool_policy.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <future>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

using namespace kcenon::thread;
using namespace kcenon;

namespace
{
	void spin_work_us(std::chrono::microseconds duration)
	{
		const auto deadline = std::chrono::steady_clock::now() + duration;
		volatile std::uint64_t sink = 0;
		while (std::chrono::steady_clock::now() < deadline)
		{
			sink = sink + 1;
		}
		(void)sink;
	}

	class tracked_job : public job
	{
	public:
		explicit tracked_job(std::atomic<int>& live_count, std::function<void()> fn = {})
			: live_count_(live_count)
			, fn_(std::move(fn))
		{
			live_count_.fetch_add(1, std::memory_order_relaxed);
		}

		~tracked_job() override
		{
			live_count_.fetch_sub(1, std::memory_order_release);
		}

		[[nodiscard]] auto do_work() -> common::VoidResult override
		{
			if (fn_)
			{
				fn_();
			}
			return common::ok();
		}

	private:
		std::atomic<int>& live_count_;
		std::function<void()> fn_;
	};

	// Total nodes in a complete k-ary tree of depth D: (k^(D+1) - 1) / (k - 1).
	// For k = 4, D = 5: 1 + 4 + 16 + 64 + 256 + 1024 = 1365 nodes.
	constexpr std::size_t kTreeFanout = 4;
	constexpr int kTreeDepth = 5;
	constexpr std::size_t kTreeTotalNodes = 1365;

	void spawn_tree_node(
		thread_pool& pool,
		int depth,
		std::chrono::microseconds node_work,
		std::atomic<std::size_t>& completed,
		std::mutex& done_mutex,
		std::condition_variable& done_cv)
	{
		if (depth > 0)
		{
			for (std::size_t i = 0; i < kTreeFanout; ++i)
			{
				auto child = std::make_unique<callback_job>(
					[&pool, depth, node_work, &completed, &done_mutex, &done_cv]() -> common::VoidResult {
						spawn_tree_node(pool, depth - 1, node_work, completed, done_mutex, done_cv);
						return common::ok();
					});
				(void)pool.enqueue(std::move(child));
			}
		}

		spin_work_us(node_work);
		if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 == kTreeTotalNodes)
		{
			std::lock_guard<std::mutex> lock(done_mutex);
			done_cv.notify_one();
		}
	}
} // namespace

TEST(WorkStealingLocalDequeTest, NestedRecursiveFanOutUsesLocalPopAndStealing)
{
	auto pool = std::make_shared<thread_pool>("nested_fanout_pool");

	worker_policy config;
	config.enable_work_stealing = true;
	config.victim_selection = steal_policy::adaptive;
	config.max_steal_attempts = 4;
	config.steal_backoff = std::chrono::microseconds(10);
	pool->add_policy(std::make_unique<work_stealing_pool_policy>(config));

	for (int i = 0; i < 4; ++i)
	{
		ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
	}
	ASSERT_TRUE(pool->start().is_ok());

	std::atomic<std::size_t> completed{0};
	std::mutex done_mutex;
	std::condition_variable done_cv;

	auto root = std::make_unique<callback_job>(
		[&pool, &completed, &done_mutex, &done_cv]() -> common::VoidResult {
			spawn_tree_node(
				*pool, kTreeDepth, std::chrono::microseconds(10),
				completed, done_mutex, done_cv);
			return common::ok();
		});
	ASSERT_TRUE(pool->enqueue(std::move(root)).is_ok());

	{
		std::unique_lock<std::mutex> lock(done_mutex);
		const bool finished = done_cv.wait_for(
			lock, std::chrono::seconds(10),
			[&completed]() { return completed.load(std::memory_order_acquire) >= kTreeTotalNodes; });
		ASSERT_TRUE(finished) << "completed=" << completed.load();
	}

	EXPECT_EQ(completed.load(), kTreeTotalNodes);

	auto* ws = pool->find_policy<work_stealing_pool_policy>("work_stealing_pool_policy");
	ASSERT_NE(ws, nullptr);
	EXPECT_GT(ws->get_local_pops(), 0u);
	EXPECT_GT(ws->get_successful_steals(), 0u);
	EXPECT_GT(ws->get_jobs_stolen(), 0u);

	ASSERT_TRUE(pool->stop().is_ok());
}

TEST(WorkStealingLocalDequeTest, NestedSubmitAndBatchFanOut)
{
	auto pool = std::make_shared<thread_pool>("nested_submit_batch_pool");

	worker_policy config;
	config.enable_work_stealing = true;
	config.victim_selection = steal_policy::round_robin;
	config.max_steal_attempts = 4;
	config.steal_backoff = std::chrono::microseconds(5);
	pool->add_policy(std::make_unique<work_stealing_pool_policy>(config));

	for (int i = 0; i < 4; ++i)
	{
		ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
	}
	ASSERT_TRUE(pool->start().is_ok());

	constexpr std::size_t kSmallBatch = 24;
	constexpr std::size_t kLargeBatch = 128; // Exercises local push (64) + global overflow (64)
	std::atomic<std::size_t> batch_completed{0};

	// Nested submit() returning futures from inside a worker
	auto submit_parent = pool->submit([pool, &batch_completed]() -> std::size_t {
		EXPECT_EQ(thread_worker::current_pool(), pool.get());
		EXPECT_NE(thread_worker::current_worker(), nullptr);

		std::vector<std::future<std::size_t>> child_futures;
		child_futures.reserve(16);
		for (std::size_t i = 0; i < 16; ++i)
		{
			child_futures.push_back(pool->submit([i]() -> std::size_t {
				spin_work_us(std::chrono::microseconds(50));
				return i + 1;
			}));
		}

		// Nested small batch (all local)
		std::vector<std::unique_ptr<job>> small_jobs;
		small_jobs.reserve(kSmallBatch);
		for (std::size_t i = 0; i < kSmallBatch; ++i)
		{
			small_jobs.push_back(std::make_unique<callback_job>([&batch_completed]() -> common::VoidResult {
				spin_work_us(std::chrono::microseconds(25));
				batch_completed.fetch_add(1, std::memory_order_relaxed);
				return common::ok();
			}));
		}
		EXPECT_TRUE(pool->enqueue_batch(std::move(small_jobs)).is_ok());

		// Nested large batch (local threshold 64 + global overflow 64)
		std::vector<std::unique_ptr<job>> large_jobs;
		large_jobs.reserve(kLargeBatch);
		for (std::size_t i = 0; i < kLargeBatch; ++i)
		{
			large_jobs.push_back(std::make_unique<callback_job>([&batch_completed]() -> common::VoidResult {
				spin_work_us(std::chrono::microseconds(25));
				batch_completed.fetch_add(1, std::memory_order_relaxed);
				return common::ok();
			}));
		}
		EXPECT_TRUE(pool->enqueue_batch(std::move(large_jobs)).is_ok());

		std::size_t sum = 0;
		for (auto& fut : child_futures)
		{
			sum += fut.get();
		}
		return sum;
	});

	EXPECT_EQ(submit_parent.get(), (16u * 17u) / 2u);

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (batch_completed.load(std::memory_order_acquire) < (kSmallBatch + kLargeBatch) &&
	       std::chrono::steady_clock::now() < deadline)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_EQ(batch_completed.load(), kSmallBatch + kLargeBatch);

	auto* ws = pool->find_policy<work_stealing_pool_policy>("work_stealing_pool_policy");
	ASSERT_NE(ws, nullptr);
	EXPECT_GT(ws->get_local_pops(), 0u);
	EXPECT_GT(ws->get_jobs_stolen(), 0u);

	ASSERT_TRUE(pool->stop().is_ok());
}

TEST(WorkStealingLocalDequeTest, CrossPoolSubmissionDoesNotUseSourceLocalDeque)
{
	auto pool_a = std::make_shared<thread_pool>("pool_a");
	auto pool_b = std::make_shared<thread_pool>("pool_b");

	worker_policy config;
	config.enable_work_stealing = true;
	config.victim_selection = steal_policy::random;
	pool_a->add_policy(std::make_unique<work_stealing_pool_policy>(config));
	pool_b->add_policy(std::make_unique<work_stealing_pool_policy>(config));

	for (int i = 0; i < 2; ++i)
	{
		ASSERT_TRUE(pool_a->enqueue(std::make_unique<thread_worker>()).is_ok());
		ASSERT_TRUE(pool_b->enqueue(std::make_unique<thread_worker>()).is_ok());
	}
	ASSERT_TRUE(pool_a->start().is_ok());
	ASSERT_TRUE(pool_b->start().is_ok());

	constexpr std::size_t kSingleTasks = 100;
	constexpr std::size_t kBatchTasks = 100;
	constexpr std::size_t kTotalTargetTasks = kSingleTasks + kBatchTasks;

	std::atomic<std::size_t> executed_on_pool_b{0};
	std::atomic<std::size_t> wrong_pool_count{0};

	// Execute submission job inside Pool A targeting Pool B
	auto driver_future = pool_a->submit([pool_a, pool_b, &executed_on_pool_b, &wrong_pool_count]() -> bool {
		if (thread_worker::current_pool() != pool_a.get())
		{
			return false;
		}

		for (std::size_t i = 0; i < kSingleTasks; ++i)
		{
			auto r = pool_b->enqueue(std::make_unique<callback_job>(
				[pool_b, &executed_on_pool_b, &wrong_pool_count]() -> common::VoidResult {
					if (thread_worker::current_pool() != pool_b.get())
					{
						wrong_pool_count.fetch_add(1, std::memory_order_relaxed);
					}
					executed_on_pool_b.fetch_add(1, std::memory_order_relaxed);
					return common::ok();
				}));
			if (r.is_err())
			{
				return false;
			}
		}

		std::vector<std::unique_ptr<job>> batch;
		batch.reserve(kBatchTasks);
		for (std::size_t i = 0; i < kBatchTasks; ++i)
		{
			batch.push_back(std::make_unique<callback_job>(
				[pool_b, &executed_on_pool_b, &wrong_pool_count]() -> common::VoidResult {
					if (thread_worker::current_pool() != pool_b.get())
					{
						wrong_pool_count.fetch_add(1, std::memory_order_relaxed);
					}
					executed_on_pool_b.fetch_add(1, std::memory_order_relaxed);
					return common::ok();
				}));
		}
		return pool_b->enqueue_batch(std::move(batch)).is_ok();
	});

	EXPECT_TRUE(driver_future.get());

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (executed_on_pool_b.load(std::memory_order_acquire) < kTotalTargetTasks &&
	       std::chrono::steady_clock::now() < deadline)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	EXPECT_EQ(executed_on_pool_b.load(), kTotalTargetTasks);
	EXPECT_EQ(wrong_pool_count.load(), 0u);

	auto* ws_a = pool_a->find_policy<work_stealing_pool_policy>("work_stealing_pool_policy");
	ASSERT_NE(ws_a, nullptr);
	EXPECT_EQ(ws_a->get_local_pops(), 0u);
	EXPECT_EQ(ws_a->get_successful_steals(), 0u);

	ASSERT_TRUE(pool_a->stop().is_ok());
	ASSERT_TRUE(pool_b->stop().is_ok());
}

TEST(WorkStealingLocalDequeTest, ImmediateStopMidFlightWithPopulatedLocalDequesZeroLeaks)
{
	std::atomic<int> live_jobs{0};

	{
		auto pool = std::make_shared<thread_pool>("immediate_stop_ws_pool");

		worker_policy config;
		config.enable_work_stealing = true;
		config.victim_selection = steal_policy::random;
		pool->add_policy(std::make_unique<work_stealing_pool_policy>(config));

		for (int i = 0; i < 4; ++i)
		{
			ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
		}
		ASSERT_TRUE(pool->start().is_ok());

		std::atomic<bool> local_populated{false};

		// Producer job pushes 400 nested tracked_jobs onto its local_deque_ before
		// yielding/sleeping so local deques contain unpopped jobs during stop(true).
		ASSERT_TRUE(pool->enqueue(std::make_unique<tracked_job>(
			live_jobs,
			[pool, &live_jobs, &local_populated]() {
				for (int i = 0; i < 400; ++i)
				{
					(void)pool->enqueue(std::make_unique<tracked_job>(live_jobs, []() {
						std::this_thread::sleep_for(std::chrono::milliseconds(2));
					}));
				}
				local_populated.store(true, std::memory_order_release);
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			})).is_ok());

		const auto wait_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while (!local_populated.load(std::memory_order_acquire) &&
		       std::chrono::steady_clock::now() < wait_deadline)
		{
			std::this_thread::yield();
		}
		ASSERT_TRUE(local_populated.load());

		ASSERT_TRUE(pool->stop(true).is_ok());
		EXPECT_FALSE(pool->is_running());
	}

	EXPECT_EQ(live_jobs.load(std::memory_order_acquire), 0);
}

TEST(WorkStealingLocalDequeTest, GracefulStopDrainsLocalDeques)
{
	std::atomic<int> live_jobs{0};
	std::atomic<int> completed_children{0};
	constexpr int kChildJobs = 120;

	{
		auto pool = std::make_shared<thread_pool>("graceful_stop_ws_pool");

		worker_policy config;
		config.enable_work_stealing = true;
		config.victim_selection = steal_policy::adaptive;
		pool->add_policy(std::make_unique<work_stealing_pool_policy>(config));

		for (int i = 0; i < 4; ++i)
		{
			ASSERT_TRUE(pool->enqueue(std::make_unique<thread_worker>()).is_ok());
		}
		ASSERT_TRUE(pool->start().is_ok());

		auto parent_done = pool->submit([pool, &live_jobs, &completed_children]() -> bool {
			for (int i = 0; i < kChildJobs; ++i)
			{
				auto res = pool->enqueue(std::make_unique<tracked_job>(
					live_jobs,
					[&completed_children]() {
						spin_work_us(std::chrono::microseconds(20));
						completed_children.fetch_add(1, std::memory_order_relaxed);
					}));
				if (res.is_err())
				{
					return false;
				}
			}
			return true;
		});

		EXPECT_TRUE(parent_done.get());
		ASSERT_TRUE(pool->stop(false).is_ok());
	}

	EXPECT_EQ(completed_children.load(), kChildJobs);
	EXPECT_EQ(live_jobs.load(std::memory_order_acquire), 0);
}

TEST(WorkStealingLocalDequeTest, BuilderWithWorkStealingAndLockFreeQueue)
{
	auto pool = thread_pool_builder("builder_ws_lockfree")
		.with_workers(4)
		.with_lockfree_queue()
		.with_work_stealing()
		.build_and_start();

	ASSERT_NE(pool, nullptr);
	ASSERT_TRUE(pool->is_running());

	std::atomic<std::size_t> completed{0};
	std::mutex done_mutex;
	std::condition_variable done_cv;

	ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(
		[pool, &completed, &done_mutex, &done_cv]() -> common::VoidResult {
			spawn_tree_node(
				*pool, kTreeDepth, std::chrono::microseconds(5),
				completed, done_mutex, done_cv);
			return common::ok();
		})).is_ok());

	{
		std::unique_lock<std::mutex> lock(done_mutex);
		const bool finished = done_cv.wait_for(
			lock, std::chrono::seconds(10),
			[&completed]() { return completed.load(std::memory_order_acquire) >= kTreeTotalNodes; });
		ASSERT_TRUE(finished);
	}

	auto* ws = pool->find_policy<work_stealing_pool_policy>("work_stealing_pool_policy");
	ASSERT_NE(ws, nullptr);
	EXPECT_GT(ws->get_local_pops(), 0u);
	EXPECT_GT(ws->get_jobs_stolen(), 0u);

	ASSERT_TRUE(pool->stop().is_ok());
}

TEST(WorkStealingLocalDequeTest, DefaultModeUnchangedNoLocalDeque)
{
	auto pool = std::make_shared<thread_pool>("default_mode_pool");
	for (int i = 0; i < 4; ++i)
	{
		auto w = std::make_unique<thread_worker>();
		EXPECT_EQ(w->get_local_deque(), nullptr);
		ASSERT_TRUE(pool->enqueue(std::move(w)).is_ok());
	}
	ASSERT_TRUE(pool->start().is_ok());

	std::atomic<int> unexpected_tls{0};
	std::atomic<std::size_t> completed{0};
	std::mutex done_mutex;
	std::condition_variable done_cv;

	ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(
		[pool, &unexpected_tls, &completed, &done_mutex, &done_cv]() -> common::VoidResult {
			if (thread_worker::current_worker() != nullptr ||
			    thread_worker::current_pool() != nullptr)
			{
				unexpected_tls.fetch_add(1, std::memory_order_relaxed);
			}
			spawn_tree_node(
				*pool, kTreeDepth, std::chrono::microseconds(2),
				completed, done_mutex, done_cv);
			return common::ok();
		})).is_ok());

	{
		std::unique_lock<std::mutex> lock(done_mutex);
		const bool finished = done_cv.wait_for(
			lock, std::chrono::seconds(10),
			[&completed]() { return completed.load(std::memory_order_acquire) >= kTreeTotalNodes; });
		ASSERT_TRUE(finished);
	}

	EXPECT_EQ(unexpected_tls.load(), 0);
	EXPECT_EQ(completed.load(), kTreeTotalNodes);
	ASSERT_TRUE(pool->stop().is_ok());
}
