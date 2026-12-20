// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file common_executor_adapter_test.cpp
 * @brief Unit tests for thread_pool_executor_adapter and common_executor_factory
 * @since 4.0.0
 */

#include <gtest/gtest.h>

#include <kcenon/thread/adapters/common_executor_adapter.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_pool_builder.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <thread>

using namespace kcenon::thread;
namespace adapters = kcenon::thread::adapters;
using namespace std::chrono_literals;

// =============================================================================
// Test fixture with a running thread pool
// =============================================================================

class ExecutorAdapterTest : public ::testing::Test {
protected:
	static constexpr std::size_t kWorkerCount = 2;

	bool wait_for_active_workers(std::size_t expected,
	                             std::chrono::milliseconds timeout = 5000ms) const {
		if (!pool_) {
			return expected == 0;
		}
		const auto deadline = std::chrono::steady_clock::now() + timeout;
		int spin = 0;
		while (pool_->get_active_worker_count() != expected) {
			if (std::chrono::steady_clock::now() >= deadline) {
				return false;
			}
			if (spin < 16) {
				++spin;
				std::this_thread::yield();
			} else {
				std::this_thread::sleep_for(1ms);
			}
		}
		return true;
	}

	void SetUp() override {
		pool_ = thread_pool_builder("adapter_test")
			.with_workers(kWorkerCount)
			.build_and_start();
		ASSERT_TRUE(wait_for_active_workers(kWorkerCount))
			<< "Timed out waiting for " << kWorkerCount << " active workers";
		adapter_ = std::make_shared<adapters::thread_pool_executor_adapter>(pool_);
	}

	void TearDown() override {
		adapter_.reset();
		if (pool_ && pool_->is_running()) {
			pool_->stop(false);
		}
	}

	std::shared_ptr<thread_pool> pool_;
	std::shared_ptr<adapters::thread_pool_executor_adapter> adapter_;
};

// Simple IJob implementation for testing
class test_job : public kcenon::common::interfaces::IJob {
public:
	explicit test_job(std::atomic<bool>& executed)
		: executed_(executed) {}

	auto execute() -> kcenon::common::VoidResult override {
		executed_.store(true);
		return kcenon::common::ok();
	}

	auto get_name() const -> std::string override {
		return "test_job";
	}

private:
	std::atomic<bool>& executed_;
};

class failing_test_job : public kcenon::common::interfaces::IJob {
public:
	auto execute() -> kcenon::common::VoidResult override {
		return kcenon::common::VoidResult(
			kcenon::common::error_info{-1, "intentional failure", "test"});
	}

	auto get_name() const -> std::string override {
		return "failing_test_job";
	}
};

// =============================================================================
// Construction tests
// =============================================================================

TEST_F(ExecutorAdapterTest, ConstructionWithPool) {
	EXPECT_NE(adapter_, nullptr);
}

TEST_F(ExecutorAdapterTest, GetThreadPoolReturnsWrappedPool) {
	EXPECT_EQ(adapter_->get_thread_pool(), pool_);
}

// =============================================================================
// submit() tests
// =============================================================================

TEST_F(ExecutorAdapterTest, SubmitExecutesTask) {
	std::atomic<bool> executed{false};

	auto future = adapter_->submit([&executed]() {
		executed.store(true);
	});

	future.get();
	EXPECT_TRUE(executed.load());
}

TEST_F(ExecutorAdapterTest, SubmitMultipleTasks) {
	std::atomic<int> counter{0};
	std::vector<std::future<void>> futures;

	for (int i = 0; i < 10; ++i) {
		futures.push_back(adapter_->submit([&counter]() {
			counter.fetch_add(1);
		}));
	}

	for (auto& f : futures) {
		f.get();
	}
	EXPECT_EQ(counter.load(), 10);
}

// =============================================================================
// execute() with IJob tests
// =============================================================================

TEST_F(ExecutorAdapterTest, ExecuteRunsJob) {
	std::atomic<bool> executed{false};
	auto job = std::make_unique<test_job>(executed);

	auto result = adapter_->execute(std::move(job));
	ASSERT_TRUE(result.is_ok());

	auto future = std::move(result.unwrap());
	future.get();
	EXPECT_TRUE(executed.load());
}

TEST_F(ExecutorAdapterTest, ExecuteFailingJobReportsError) {
	auto job = std::make_unique<failing_test_job>();

	auto result = adapter_->execute(std::move(job));
	ASSERT_TRUE(result.is_ok());

	auto future = std::move(result.unwrap());
	EXPECT_THROW(future.get(), std::runtime_error);
}

// =============================================================================
// State query tests
// =============================================================================

TEST_F(ExecutorAdapterTest, WorkerCountMatchesPool) {
	EXPECT_EQ(adapter_->worker_count(), kWorkerCount);
	EXPECT_EQ(adapter_->worker_count(), pool_->get_active_worker_count());
}

TEST_F(ExecutorAdapterTest, IsRunningReflectsPool) {
	EXPECT_TRUE(adapter_->is_running());
}

TEST_F(ExecutorAdapterTest, PendingTasksInitiallyZero) {
	// After setup (no tasks submitted), pending should be 0
	EXPECT_EQ(adapter_->pending_tasks(), 0u);
}

// =============================================================================
// shutdown() tests
// =============================================================================

TEST_F(ExecutorAdapterTest, ShutdownStopsPool) {
	adapter_->shutdown(true);
	EXPECT_FALSE(adapter_->is_running());
}

// =============================================================================
// Factory tests
// =============================================================================

TEST_F(ExecutorAdapterTest, FactoryCreatesAdapter) {
	auto executor = adapters::common_executor_factory::create_from_thread_pool(pool_);
	EXPECT_NE(executor, nullptr);
	EXPECT_TRUE(executor->is_running());
}

TEST_F(ExecutorAdapterTest, FactoryAdapterExecutesJob) {
	auto executor = adapters::common_executor_factory::create_from_thread_pool(pool_);

	std::atomic<bool> executed{false};
	auto job = std::make_unique<test_job>(executed);

	auto result = executor->execute(std::move(job));
	ASSERT_TRUE(result.is_ok());

	auto future = std::move(result.unwrap());
	future.get();
	EXPECT_TRUE(executed.load());
}

// =============================================================================
// Null pool handling tests
// =============================================================================

TEST(ExecutorAdapterNullTest, NullPoolWorkerCountZero) {
	adapters::thread_pool_executor_adapter adapter(nullptr);
	EXPECT_EQ(adapter.worker_count(), 0u);
}

TEST(ExecutorAdapterNullTest, NullPoolNotRunning) {
	adapters::thread_pool_executor_adapter adapter(nullptr);
	EXPECT_FALSE(adapter.is_running());
}

TEST(ExecutorAdapterNullTest, NullPoolPendingZero) {
	adapters::thread_pool_executor_adapter adapter(nullptr);
	EXPECT_EQ(adapter.pending_tasks(), 0u);
}
