// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include "gtest/gtest.h"

#include <kcenon/thread/impl/typed_pool/priority_aging_config.h>
#include <kcenon/thread/impl/typed_pool/aging_typed_job.h>
#include <kcenon/thread/impl/typed_pool/aging_typed_job_queue.h>
#include <kcenon/thread/impl/typed_pool/typed_thread_pool.h>
#include <kcenon/thread/impl/typed_pool/typed_thread_worker.h>
#include <kcenon/thread/core/callback_job.h>

#include <atomic>
#include <chrono>
#include <latch>
#include <memory>
#include <thread>
#include <vector>

using namespace kcenon::thread;
using namespace kcenon::common;

// ============================================================================
// aged_priority tests
// ============================================================================

TEST(aged_priority_test, effective_priority_no_boost)
{
	aged_priority<job_types> ap{job_types::Background, 0, std::chrono::steady_clock::now()};

	EXPECT_EQ(ap.effective_priority(), job_types::Background);
	EXPECT_EQ(ap.boost, 0);
}

TEST(aged_priority_test, effective_priority_with_boost)
{
	aged_priority<job_types> ap{job_types::Background, 0, std::chrono::steady_clock::now()};

	ap.apply_boost(1, 3);
	EXPECT_EQ(ap.boost, 1);
	// Background (2) - 1 = 1 (Batch)
	EXPECT_EQ(ap.effective_priority(), job_types::Batch);

	ap.apply_boost(1, 3);
	EXPECT_EQ(ap.boost, 2);
	// Background (2) - 2 = 0 (RealTime)
	EXPECT_EQ(ap.effective_priority(), job_types::RealTime);
}

TEST(aged_priority_test, max_boost_cap)
{
	aged_priority<job_types> ap{job_types::Background, 0, std::chrono::steady_clock::now()};

	ap.apply_boost(5, 3);  // Request 5, but max is 3
	EXPECT_EQ(ap.boost, 3);
	EXPECT_TRUE(ap.is_max_boosted(3));
}

TEST(aged_priority_test, reset_boost)
{
	aged_priority<job_types> ap{job_types::Background, 0, std::chrono::steady_clock::now()};

	ap.apply_boost(2, 3);
	EXPECT_EQ(ap.boost, 2);

	ap.reset_boost();
	EXPECT_EQ(ap.boost, 0);
	EXPECT_EQ(ap.effective_priority(), job_types::Background);
}

TEST(aged_priority_test, wait_time)
{
	auto enqueue_time = std::chrono::steady_clock::now();
	aged_priority<job_types> ap{job_types::Background, 0, enqueue_time};

	std::this_thread::sleep_for(std::chrono::milliseconds(50));

	auto wait = ap.wait_time();
	EXPECT_GE(wait.count(), 50);
}

// ============================================================================
// aging_typed_job tests
// ============================================================================

TEST(aging_typed_job_test, construction)
{
	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[]() -> VoidResult { return ok(); },
		"test_job"
	);

	EXPECT_EQ(job->priority(), job_types::Background);
	EXPECT_EQ(job->effective_priority(), job_types::Background);
	EXPECT_EQ(job->get_max_boost(), 3);
}

TEST(aging_typed_job_test, apply_boost)
{
	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[]() -> VoidResult { return ok(); }
	);

	job->apply_boost(1);
	EXPECT_EQ(job->effective_priority(), job_types::Batch);

	job->apply_boost(1);
	EXPECT_EQ(job->effective_priority(), job_types::RealTime);
}

TEST(aging_typed_job_test, set_max_boost)
{
	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[]() -> VoidResult { return ok(); }
	);

	job->set_max_boost(1);
	EXPECT_EQ(job->get_max_boost(), 1);

	job->apply_boost(5);
	EXPECT_EQ(job->get_aged_priority().boost, 1);
}

TEST(aging_typed_job_test, execute)
{
	std::atomic<bool> executed{false};

	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[&executed]() -> VoidResult {
			executed = true;
			return ok();
		}
	);

	auto result = job->do_work();
	EXPECT_FALSE(result.is_err());
	EXPECT_TRUE(executed.load());
}

TEST(aging_typed_job_test, to_job_info)
{
	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[]() -> VoidResult { return ok(); },
		"info_test_job"
	);

	job->apply_boost(2);

	auto info = job->to_job_info();
	EXPECT_EQ(info.job_name, "info_test_job");
	EXPECT_EQ(info.priority_boost, 2);
}

// ============================================================================
// aging_typed_job_queue tests
// ============================================================================

TEST(aging_typed_job_queue_test, construction)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100},
		.priority_boost_per_interval = 1,
		.max_priority_boost = 3
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);
	EXPECT_FALSE(queue->is_aging_running());
}

TEST(aging_typed_job_queue_test, start_stop_aging)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100}
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);

	queue->start_aging();
	EXPECT_TRUE(queue->is_aging_running());

	queue->stop_aging();
	EXPECT_FALSE(queue->is_aging_running());
}

TEST(aging_typed_job_queue_test, enqueue_job)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100}
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);

	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[]() -> VoidResult { return ok(); }
	);

	auto result = queue->enqueue(std::move(job));
	EXPECT_FALSE(result.is_err());
}

TEST(aging_typed_job_queue_test, aging_stats)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{50},
		.priority_boost_per_interval = 1,
		.max_priority_boost = 3
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);

	auto stats = queue->get_aging_stats();
	EXPECT_EQ(stats.total_boosts_applied, 0);
	EXPECT_EQ(stats.starvation_alerts, 0);
}

TEST(aging_typed_job_queue_test, starvation_detection)
{
	std::atomic<int> starvation_count{0};

	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{10},
		.starvation_threshold = std::chrono::seconds{0},  // Immediate detection
		.starvation_callback = [&starvation_count](const job_info&) {
			++starvation_count;
		}
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);

	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[]() -> VoidResult { return ok(); }
	);

	auto result = queue->enqueue(std::move(job));
	EXPECT_FALSE(result.is_err());

	queue->start_aging();
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	queue->stop_aging();

	EXPECT_GT(starvation_count.load(), 0);
}

// ============================================================================
// typed_thread_pool priority aging integration tests
// ============================================================================

TEST(typed_thread_pool_aging_test, enable_disable_aging)
{
	auto pool = std::make_shared<typed_thread_pool>();

	auto worker = std::make_unique<typed_thread_worker>();
	auto enqueue_result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(enqueue_result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100},
		.max_priority_boost = 3
	};

	pool->enable_priority_aging(config);
	EXPECT_TRUE(pool->is_priority_aging_enabled());

	pool->disable_priority_aging();
	EXPECT_FALSE(pool->is_priority_aging_enabled());

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

TEST(typed_thread_pool_aging_test, get_aging_stats)
{
	auto pool = std::make_shared<typed_thread_pool>();

	auto worker = std::make_unique<typed_thread_worker>();
	auto enqueue_result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(enqueue_result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	pool->enable_priority_aging({
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100}
	});

	auto stats = pool->get_aging_stats();
	EXPECT_EQ(stats.total_boosts_applied, 0);

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

// TODO: Fix this test - there's an issue with job queue replacement after pool start
TEST(typed_thread_pool_aging_test, DISABLED_enqueue_aging_job)
{
	auto pool = std::make_shared<typed_thread_pool>();

	auto worker = std::make_unique<typed_thread_worker>();
	auto enqueue_result = pool->enqueue(std::move(worker));
	EXPECT_FALSE(enqueue_result.is_err());

	auto start_result = pool->start();
	EXPECT_FALSE(start_result.is_err());

	pool->enable_priority_aging({
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100}
	});

	std::atomic<bool> executed{false};
	auto job = std::make_unique<aging_typed_job_t<job_types>>(
		job_types::Background,
		[&executed]() -> VoidResult {
			executed = true;
			return ok();
		}
	);

	auto job_result = pool->enqueue(std::move(job));
	EXPECT_FALSE(job_result.is_err());

	// Wait for job to execute
	std::this_thread::sleep_for(std::chrono::milliseconds(500));

	EXPECT_TRUE(executed.load());

	auto stop_result = pool->stop(false);
	EXPECT_FALSE(stop_result.is_err());
}

// ============================================================================
// Aging curve tests
// ============================================================================

TEST(aging_curve_test, linear_curve)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100},
		.priority_boost_per_interval = 1,
		.max_priority_boost = 5,
		.curve = aging_curve::linear
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);
	EXPECT_EQ(queue->get_aging_config().curve, aging_curve::linear);
}

TEST(aging_curve_test, exponential_curve)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100},
		.curve = aging_curve::exponential,
		.exponential_factor = 2.0
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);
	EXPECT_EQ(queue->get_aging_config().curve, aging_curve::exponential);
	EXPECT_EQ(queue->get_aging_config().exponential_factor, 2.0);
}

TEST(aging_curve_test, logarithmic_curve)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{100},
		.curve = aging_curve::logarithmic
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);
	EXPECT_EQ(queue->get_aging_config().curve, aging_curve::logarithmic);
}

// Regression test for Issue #807:
// 1. Concurrent dequeue() and dequeue(types) racing on the last job must never
//    deadlock future enqueue() or stop() calls while holding queues_mutex_.
// 2. Concurrent get_or_create_queue() across multiple priorities and
//    unregister_aging_job() O(1) swap-and-pop must remain race-free even while
//    background aging ticks run.
TEST(aging_typed_job_queue_regression_test, concurrent_dequeue_enqueue_and_stop_no_deadlock)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{5},
		.priority_boost_per_interval = 1,
		.max_priority_boost = 2
	};

	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);
	queue->start_aging();

	constexpr int num_producers = 4;
	constexpr int num_consumers = 4;
	constexpr int jobs_per_producer = 250;
	const std::vector<job_types> priorities{
		job_types::RealTime,
		job_types::Batch,
		job_types::Background
	};

	std::atomic<int> produced{0};
	std::atomic<int> consumed{0};
	std::atomic<bool> producers_done{false};
	std::latch start_gate(num_producers + num_consumers);

	std::vector<std::thread> consumers;
	consumers.reserve(num_consumers);
	for (int c = 0; c < num_consumers; ++c)
	{
		consumers.emplace_back([&, c]() {
			start_gate.arrive_and_wait();
			int iter = 0;
			while (!producers_done.load(std::memory_order_acquire) || !queue->empty(priorities))
			{
				if ((iter++ % 2) == 0)
				{
					auto res = queue->dequeue();
					if (res.is_ok())
					{
						(void)res.value()->do_work();
						consumed.fetch_add(1, std::memory_order_relaxed);
						continue;
					}
				}
				else
				{
					auto res = queue->dequeue(priorities);
					if (res.is_ok())
					{
						(void)res.value()->do_work();
						consumed.fetch_add(1, std::memory_order_relaxed);
						continue;
					}
				}
				if ((iter % 16) == 0 && (c % 2) == 0)
				{
					queue->apply_aging();
				}
				std::this_thread::yield();
			}
		});
	}

	std::vector<std::thread> producers;
	producers.reserve(num_producers);
	for (int p = 0; p < num_producers; ++p)
	{
		producers.emplace_back([&, p]() {
			start_gate.arrive_and_wait();
			for (int i = 0; i < jobs_per_producer; ++i)
			{
				const auto prio = priorities[static_cast<std::size_t>(p + i) % priorities.size()];
				auto j = std::make_unique<aging_typed_job_t<job_types>>(
					prio,
					[]() -> VoidResult { return ok(); }
				);
				if (queue->enqueue(std::move(j)).is_ok())
				{
					produced.fetch_add(1, std::memory_order_relaxed);
				}
			}
		});
	}

	for (auto& t : producers)
	{
		t.join();
	}
	producers_done.store(true, std::memory_order_release);
	for (auto& t : consumers)
	{
		t.join();
	}

	// Drain any straggling jobs and verify aging vector cleanup triggers no UAF
	while (true)
	{
		auto rem = queue->dequeue();
		if (rem.is_err())
		{
			break;
		}
		(void)rem.value()->do_work();
		consumed.fetch_add(1, std::memory_order_relaxed);
	}
	queue->apply_aging();
	queue->stop();
	queue->stop_aging();

	EXPECT_EQ(produced.load(), num_producers * jobs_per_producer);
	EXPECT_EQ(consumed.load(), produced.load());
}

// Regression test for Issue #807: verify base job conversions and typed dequeues
// never leak job instances when dynamic_cast<typed_job_t*> returns nullptr.
TEST(aging_typed_job_queue_regression_test, base_job_enqueue_dequeue_no_leak)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{50}
	};
	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);

	std::atomic<int> live_count{0};
	constexpr int total_plain_jobs = 8;

	for (int i = 0; i < total_plain_jobs; ++i)
	{
		live_count.fetch_add(1, std::memory_order_relaxed);
		auto tracker = std::shared_ptr<void>(nullptr, [&live_count](void*) {
			live_count.fetch_sub(1, std::memory_order_relaxed);
		});
		std::unique_ptr<job> base_job = std::make_unique<callback_job>(
			[tracker]() -> VoidResult {
				(void)tracker;
				return ok();
			},
			"plain_base_job"
		);
		ASSERT_TRUE(queue->enqueue(std::move(base_job)).is_ok());
	}

	const std::vector<job_types> all_types{
		job_types::RealTime,
		job_types::Batch,
		job_types::Background
	};

	// Untyped dequeue returns the plain job cleanly
	for (int i = 0; i < total_plain_jobs / 2; ++i)
	{
		auto res = queue->dequeue();
		ASSERT_TRUE(res.is_ok());
		ASSERT_TRUE(res.value()->do_work().is_ok());
	}

	// Typed dequeue skips non-typed jobs safely without leaking ownership
	for (int i = 0; i < total_plain_jobs / 2; ++i)
	{
		auto res = queue->dequeue(all_types);
		EXPECT_TRUE(res.is_err());
	}
	EXPECT_EQ(live_count.load(), 0);

	// Enqueueing a typed job still succeeds via typed dequeue
	{
		live_count.fetch_add(1, std::memory_order_relaxed);
		auto tracker = std::shared_ptr<void>(nullptr, [&live_count](void*) {
			live_count.fetch_sub(1, std::memory_order_relaxed);
		});
		auto typed_job = std::make_unique<aging_typed_job_t<job_types>>(
			job_types::Batch,
			[tracker]() -> VoidResult {
				(void)tracker;
				return ok();
			}
		);
		ASSERT_TRUE(queue->enqueue(std::move(typed_job)).is_ok());
	}
	{
		auto res = queue->dequeue(all_types);
		ASSERT_TRUE(res.is_ok());
		ASSERT_TRUE(res.value()->do_work().is_ok());
	}

	EXPECT_EQ(live_count.load(), 0);
	queue->stop();
}

// Phase P2 (#816): Verify O(1) swap-and-pop unregister and fixed-array queues at scale
TEST(aging_typed_job_queue_regression_test, large_scale_enqueue_dequeue_and_clear)
{
	priority_aging_config config{
		.enabled = true,
		.aging_interval = std::chrono::milliseconds{25},
		.priority_boost_per_interval = 1,
		.max_priority_boost = 3
	};
	auto queue = std::make_shared<aging_typed_job_queue_t<job_types>>(config);
	queue->start_aging();

	constexpr int total_jobs = 10000;
	const std::vector<job_types> all_types{
		job_types::RealTime,
		job_types::Batch,
		job_types::Background
	};

	std::atomic<int> executed{0};
	for (int i = 0; i < total_jobs; ++i)
	{
		const auto prio = all_types[static_cast<std::size_t>(i) % all_types.size()];
		auto j = std::make_unique<aging_typed_job_t<job_types>>(
			prio,
			[&executed]() -> VoidResult {
				executed.fetch_add(1, std::memory_order_relaxed);
				return ok();
			}
		);
		ASSERT_TRUE(queue->enqueue(std::move(j)).is_ok());
	}

	EXPECT_EQ(queue->size(), static_cast<std::size_t>(total_jobs));
	EXPECT_FALSE(queue->empty(all_types));

	int dequeued = 0;
	while (true)
	{
		auto res = queue->dequeue(all_types);
		if (res.is_err())
		{
			break;
		}
		ASSERT_TRUE(res.value()->do_work().is_ok());
		++dequeued;
	}

	EXPECT_EQ(dequeued, total_jobs);
	EXPECT_EQ(executed.load(), total_jobs);
	EXPECT_EQ(queue->size(), 0u);
	EXPECT_TRUE(queue->empty(all_types));

	// Verify clear() untracks all remaining jobs before destroying them while aging is active
	for (int i = 0; i < 500; ++i)
	{
		auto j = std::make_unique<aging_typed_job_t<job_types>>(
			job_types::Background,
			[]() -> VoidResult { return ok(); }
		);
		ASSERT_TRUE(queue->enqueue(std::move(j)).is_ok());
	}
	queue->clear();
	queue->apply_aging();
	EXPECT_EQ(queue->size(), 0u);
	EXPECT_TRUE(queue->empty(all_types));

	queue->stop();
	queue->stop_aging();
}
