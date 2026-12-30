// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <gtest/gtest.h>

#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/future_job.h>
#include <kcenon/thread/core/job_slab_allocator.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_worker.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <thread>
#include <vector>

namespace kcenon::thread::test
{
namespace
{
#if defined(__has_feature)
#define THREAD_TEST_HAS_ASAN __has_feature(address_sanitizer)
#define THREAD_TEST_HAS_MSAN __has_feature(memory_sanitizer)
#else
#define THREAD_TEST_HAS_ASAN 0
#define THREAD_TEST_HAS_MSAN 0
#endif

struct ThrowingCallbackJob : public callback_job
{
	explicit ThrowingCallbackJob(bool should_throw)
		: callback_job([]() -> common::VoidResult { return common::ok(); })
	{
		if (should_throw)
		{
			throw std::runtime_error("intentional ctor failure");
		}
	}
};

struct OversizedDerivedCallbackJob : public callback_job
{
	OversizedDerivedCallbackJob()
		: callback_job([]() -> common::VoidResult { return common::ok(); })
	{
	}

	std::uint8_t extra_payload[384]{};
};

struct ThrowingOversizedCallbackJob : public callback_job
{
	explicit ThrowingOversizedCallbackJob(bool should_throw)
		: callback_job([]() -> common::VoidResult { return common::ok(); })
	{
		if (should_throw)
		{
			throw std::runtime_error("intentional oversized ctor failure");
		}
	}

	std::uint8_t extra_payload[384]{};
};

struct alignas(512) OverAlignedDerivedCallbackJob : public callback_job
{
	explicit OverAlignedDerivedCallbackJob(bool should_throw = false)
		: callback_job([]() -> common::VoidResult { return common::ok(); })
	{
		if (should_throw)
		{
			throw std::runtime_error("intentional over-aligned ctor failure");
		}
	}

	std::uint64_t marker{0xDEADBEEFCAFEBABEULL};
};

template <std::size_t Align, std::size_t PayloadSize, bool ThrowOnCopy>
struct CustomCallable
{
	alignas(Align) std::uint8_t data[PayloadSize]{};
	int value{7};

	CustomCallable() = default;

	CustomCallable(const CustomCallable& other)
		: value(other.value)
	{
		if constexpr (ThrowOnCopy)
		{
			throw std::runtime_error("intentional callable copy failure");
		}
	}

	CustomCallable(CustomCallable&& other) noexcept
		: value(other.value)
	{
	}

	auto operator()() const -> int
	{
		return value;
	}
};

auto create_started_pool(std::size_t workers) -> std::shared_ptr<thread_pool>
{
	auto pool = std::make_shared<thread_pool>("slab_test_pool");
	std::vector<std::unique_ptr<thread_worker>> worker_ptrs;
	worker_ptrs.reserve(workers);
	for (std::size_t i = 0; i < workers; ++i)
	{
		worker_ptrs.push_back(std::make_unique<thread_worker>());
	}
	EXPECT_TRUE(pool->enqueue_batch(std::move(worker_ptrs)).is_ok());
	EXPECT_TRUE(pool->start().is_ok());
	return pool;
}

class SlabCacheScopeGuard
{
public:
	~SlabCacheScopeGuard()
	{
		job_slab_allocator::trim_thread_cache();
	}
};
} // namespace

TEST(JobSlabAllocatorTest, SizeClassesAndAlignment)
{
	SlabCacheScopeGuard guard;

	static_assert(sizeof(callback_job) <= kJobSlabMaxObjectSize,
				  "callback_job must fit within max slab class");
	static_assert(sizeof(inline_callable_job<CustomCallable<8, 8, false>>) <= kJobSlabMaxObjectSize,
				  "small inline_callable_job must fit within max slab class");
	static_assert(
		sizeof(typed_future_job<CustomCallable<8, 8, false>, int>) <= kJobSlabMaxObjectSize,
		"small typed_future_job must fit within max slab class");

	const std::size_t default_align =
		job_slab_allocator::is_bypassed() ? alignof(std::max_align_t) : 64u;

	void* p64 = job_slab_allocator::allocate(32);
	ASSERT_NE(p64, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p64) % default_align, 0u);
	job_slab_allocator::deallocate(p64, 32);

	void* p128 = job_slab_allocator::allocate(96);
	ASSERT_NE(p128, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p128) % default_align, 0u);
	job_slab_allocator::deallocate(p128, 96);

	void* p192 = job_slab_allocator::allocate(168);
	ASSERT_NE(p192, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p192) % default_align, 0u);
	job_slab_allocator::deallocate(p192, 168);

	void* p256 = job_slab_allocator::allocate(220);
	ASSERT_NE(p256, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p256) % default_align, 0u);
	job_slab_allocator::deallocate(p256, 220);

	void* pa160_128 = job_slab_allocator::allocate(160, std::align_val_t{128});
	ASSERT_NE(pa160_128, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(pa160_128) % 128, 0u);
	job_slab_allocator::deallocate(pa160_128, 160, std::align_val_t{128});

	void* pa64 = job_slab_allocator::allocate(64, std::align_val_t{64});
	ASSERT_NE(pa64, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(pa64) % 64, 0u);
	job_slab_allocator::deallocate(pa64, 64, std::align_val_t{64});

	void* pa128 = job_slab_allocator::allocate(64, std::align_val_t{128});
	ASSERT_NE(pa128, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(pa128) % 128, 0u);
	job_slab_allocator::deallocate(pa128, 64, std::align_val_t{128});

	void* pa256 = job_slab_allocator::allocate(64, std::align_val_t{256});
	ASSERT_NE(pa256, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(pa256) % 256, 0u);
	job_slab_allocator::deallocate(pa256, 64, std::align_val_t{256});
}

TEST(JobSlabAllocatorTest, OversizedAndOverAlignedFallback)
{
	SlabCacheScopeGuard guard;
	const auto before = job_slab_allocator::get_stats();

	void* big = job_slab_allocator::allocate(512);
	ASSERT_NE(big, nullptr);
	job_slab_allocator::deallocate(big, 512);

	void* over_aligned = job_slab_allocator::allocate(128, std::align_val_t{512});
	ASSERT_NE(over_aligned, nullptr);
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(over_aligned) % 512, 0u);
	job_slab_allocator::deallocate(over_aligned, 128, std::align_val_t{512});

	std::unique_ptr<job> derived_big = std::make_unique<OversizedDerivedCallbackJob>();
	EXPECT_TRUE(derived_big->do_work().is_ok());
	derived_big.reset();

	std::unique_ptr<job> derived_aligned = std::make_unique<OverAlignedDerivedCallbackJob>();
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(derived_aligned.get()) % 512, 0u);
	EXPECT_TRUE(derived_aligned->do_work().is_ok());
	derived_aligned.reset();

	using LargeInlineJob = inline_callable_job<CustomCallable<8, 512, false>>;
	auto large_inline = std::make_unique<LargeInlineJob>(CustomCallable<8, 512, false>{});
	EXPECT_TRUE(large_inline->do_work().is_ok());
	large_inline.reset();

	using OverAlignedFutureJob = typed_future_job<CustomCallable<512, 16, false>, int>;
	auto over_future = std::make_unique<OverAlignedFutureJob>(CustomCallable<512, 16, false>{});
	EXPECT_EQ(reinterpret_cast<std::uintptr_t>(over_future.get()) % 512, 0u);
	auto fut = over_future->get_future();
	std::unique_ptr<job> over_future_base = std::move(over_future);
	EXPECT_TRUE(over_future_base->do_work().is_ok());
	EXPECT_EQ(fut.get(), 7);
	over_future_base.reset();

	if (!job_slab_allocator::is_bypassed())
	{
		const auto after = job_slab_allocator::get_stats();
		EXPECT_GE(after.fallback_allocations - before.fallback_allocations, 6u);
	}
}

TEST(JobSlabAllocatorTest, ExceptionSafetyOnConstructorThrow)
{
	SlabCacheScopeGuard guard;

	EXPECT_THROW(static_cast<void>(new ThrowingCallbackJob(true)), std::runtime_error);
	EXPECT_THROW(static_cast<void>(new (std::nothrow) ThrowingCallbackJob(true)),
				 std::runtime_error);
	EXPECT_THROW(static_cast<void>(new ThrowingOversizedCallbackJob(true)), std::runtime_error);
	EXPECT_THROW(static_cast<void>(new (std::nothrow) ThrowingOversizedCallbackJob(true)),
				 std::runtime_error);
	EXPECT_THROW(static_cast<void>(new OverAlignedDerivedCallbackJob(true)), std::runtime_error);
	EXPECT_THROW(static_cast<void>(new (std::nothrow) OverAlignedDerivedCallbackJob(true)),
				 std::runtime_error);

	const CustomCallable<8, 8, true> small_throwing;
	EXPECT_THROW(
		static_cast<void>(std::make_unique<inline_callable_job<CustomCallable<8, 8, true>>>(small_throwing)),
		std::runtime_error);
	EXPECT_THROW(
		static_cast<void>(
			new (std::nothrow) inline_callable_job<CustomCallable<8, 8, true>>(small_throwing)),
		std::runtime_error);

	const CustomCallable<128, 16, true> aligned_throwing;
	EXPECT_THROW(
		static_cast<void>(
			std::make_unique<typed_future_job<CustomCallable<128, 16, true>, int>>(aligned_throwing)),
		std::runtime_error);

	const CustomCallable<512, 16, true> over_aligned_throwing;
	EXPECT_THROW(
		static_cast<void>(
			new (std::nothrow)
				typed_future_job<CustomCallable<512, 16, true>, int>(over_aligned_throwing)),
		std::runtime_error);
}

TEST(JobSlabAllocatorTest, PlacementAndNothrowOperators)
{
	SlabCacheScopeGuard guard;

	alignas(callback_job) std::uint8_t storage[sizeof(callback_job)];
	auto* placed = new (storage) callback_job([]() -> common::VoidResult { return common::ok(); });
	EXPECT_TRUE(placed->do_work().is_ok());
	placed->~callback_job();

	std::unique_ptr<callback_job> nothrow_cb(
		new (std::nothrow) callback_job([]() -> common::VoidResult { return common::ok(); }));
	ASSERT_NE(nothrow_cb, nullptr);
	EXPECT_TRUE(nothrow_cb->do_work().is_ok());
	nothrow_cb.reset();

	auto callable_job = make_callable_job([]() { return; }, "callable_nothrow");
	ASSERT_NE(callable_job, nullptr);
	EXPECT_TRUE(callable_job->do_work().is_ok());
}

TEST(JobSlabAllocatorTest, CrossThreadProducerWorkerStress)
{
	SlabCacheScopeGuard guard;
	auto pool = create_started_pool(4);

	constexpr std::size_t kProducers = 4;
	constexpr std::size_t kJobsPerProducer = 5000;
	constexpr std::size_t kTotalJobs = kProducers * kJobsPerProducer;
	std::atomic<std::size_t> completed{0};
	std::mutex done_mutex;
	std::condition_variable done_cv;

	auto notify_done = [&]() {
		if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 == kTotalJobs)
		{
			std::lock_guard<std::mutex> lock(done_mutex);
			done_cv.notify_one();
		}
	};

	std::vector<std::thread> producers;
	producers.reserve(kProducers);
	for (std::size_t p = 0; p < kProducers; ++p)
	{
		producers.emplace_back([&]() {
			for (std::size_t i = 0; i < kJobsPerProducer; ++i)
			{
				if ((i & 1u) == 0u)
				{
					auto j = std::make_unique<callback_job>([&notify_done]() -> common::VoidResult {
						notify_done();
						return common::ok();
					});
					ASSERT_TRUE(pool->enqueue(std::move(j)).is_ok());
				}
				else
				{
					auto j = make_callable_job([&notify_done]() { notify_done(); });
					ASSERT_TRUE(pool->enqueue(std::move(j)).is_ok());
				}
			}
		});
	}

	for (auto& t : producers)
	{
		t.join();
	}

	{
		std::unique_lock<std::mutex> lock(done_mutex);
		done_cv.wait(lock, [&]() { return completed.load(std::memory_order_acquire) == kTotalJobs; });
	}

	EXPECT_TRUE(pool->stop(false).is_ok());
	EXPECT_EQ(completed.load(std::memory_order_acquire), kTotalJobs);
}

TEST(JobSlabAllocatorTest, ShortLivedProducerExitWithInFlightJobs)
{
	SlabCacheScopeGuard guard;
	job_slab_allocator::trim_thread_cache();
	const auto baseline = job_slab_allocator::get_stats();

	constexpr std::size_t kProducers = 16;
	constexpr std::size_t kJobsPerProducer = 500;
	constexpr std::size_t kTotalJobs = kProducers * kJobsPerProducer;

	std::atomic<std::size_t> completed{0};
	std::mutex done_mutex;
	std::condition_variable done_cv;

	std::vector<std::unique_ptr<job>> deferred_jobs;
	deferred_jobs.reserve(kTotalJobs);
	std::mutex queue_mutex;

	{
		std::vector<std::thread> producers;
		producers.reserve(kProducers);
		for (std::size_t p = 0; p < kProducers; ++p)
		{
			producers.emplace_back([&]() {
				std::vector<std::unique_ptr<job>> local_batch;
				local_batch.reserve(kJobsPerProducer);
				for (std::size_t i = 0; i < kJobsPerProducer; ++i)
				{
					local_batch.push_back(std::make_unique<callback_job>(
						[&completed, &done_mutex, &done_cv, kTotalJobs]() -> common::VoidResult {
							if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 == kTotalJobs)
							{
								std::lock_guard<std::mutex> lock(done_mutex);
								done_cv.notify_one();
							}
							return common::ok();
						}));
				}
				std::lock_guard<std::mutex> lock(queue_mutex);
				for (auto& item : local_batch)
				{
					deferred_jobs.push_back(std::move(item));
				}
			});
		}
		for (auto& t : producers)
		{
			t.join();
		}
	}

	// All 16 producer threads have already exited and released their TLS caches,
	// while all 8,000 jobs remain alive on orphaned slabs.
	auto pool = create_started_pool(4);
	EXPECT_TRUE(pool->enqueue_batch(std::move(deferred_jobs)).is_ok());
	{
		std::unique_lock<std::mutex> lock(done_mutex);
		done_cv.wait(lock, [&]() { return completed.load(std::memory_order_acquire) == kTotalJobs; });
	}
	EXPECT_TRUE(pool->stop(false).is_ok());
	pool.reset();

	if (!job_slab_allocator::is_bypassed())
	{
		const auto after = job_slab_allocator::get_stats();
		EXPECT_GT(after.slabs_created, baseline.slabs_created);
		EXPECT_EQ(after.active_slabs, baseline.active_slabs);
	}
}

TEST(JobSlabAllocatorTest, ConcurrentOrphanHandoffStress)
{
	SlabCacheScopeGuard guard;
	job_slab_allocator::trim_thread_cache();
	const auto baseline = job_slab_allocator::get_stats();

	constexpr std::size_t kProducers = 12;
	constexpr std::size_t kJobsPerProducer = 300;
	constexpr std::size_t kTotalJobs = kProducers * kJobsPerProducer;

	std::mutex queue_mutex;
	std::vector<std::unique_ptr<job>> shared_jobs;
	shared_jobs.reserve(kTotalJobs);
	std::atomic<std::size_t> producers_done{0};
	std::atomic<std::size_t> executed{0};

	std::vector<std::thread> consumers;
	consumers.reserve(4);
	for (std::size_t c = 0; c < 4; ++c)
	{
		consumers.emplace_back([&]() {
			while (true)
			{
				std::unique_ptr<job> item;
				{
					std::lock_guard<std::mutex> lock(queue_mutex);
					if (!shared_jobs.empty())
					{
						item = std::move(shared_jobs.back());
						shared_jobs.pop_back();
					}
					else if (producers_done.load(std::memory_order_acquire) == kProducers)
					{
						return;
					}
				}
				if (item)
				{
					EXPECT_TRUE(item->do_work().is_ok());
					executed.fetch_add(1, std::memory_order_relaxed);
				}
				else
				{
					std::this_thread::yield();
				}
			}
		});
	}

	std::vector<std::thread> producers;
	producers.reserve(kProducers);
	for (std::size_t p = 0; p < kProducers; ++p)
	{
		producers.emplace_back([&]() {
			for (std::size_t i = 0; i < kJobsPerProducer; ++i)
			{
				auto j = std::make_unique<typed_future_job<CustomCallable<8, 8, false>, int>>(
					CustomCallable<8, 8, false>{});
				std::lock_guard<std::mutex> lock(queue_mutex);
				shared_jobs.push_back(std::move(j));
			}
			producers_done.fetch_add(1, std::memory_order_release);
		});
	}

	for (auto& p : producers)
	{
		p.join();
	}
	for (auto& c : consumers)
	{
		c.join();
	}

	EXPECT_EQ(executed.load(std::memory_order_acquire), kTotalJobs);

	if (!job_slab_allocator::is_bypassed())
	{
		const auto after = job_slab_allocator::get_stats();
		EXPECT_EQ(after.active_slabs, baseline.active_slabs);
	}
}

TEST(JobSlabAllocatorTest, BoundedMemoryReclamationAfterBurst)
{
	SlabCacheScopeGuard guard;
	job_slab_allocator::trim_thread_cache();
	const auto baseline = job_slab_allocator::get_stats();

	std::thread worker([]() {
		constexpr std::size_t kBurstSize = 4000;
		std::vector<std::unique_ptr<job>> burst;
		burst.reserve(kBurstSize);
		for (std::size_t i = 0; i < kBurstSize; ++i)
		{
			burst.push_back(
				std::make_unique<callback_job>([]() -> common::VoidResult { return common::ok(); }));
		}
		burst.clear();

		// Allocate and free a small batch after clearing the burst, then trim.
		for (std::size_t i = 0; i < 64; ++i)
		{
			auto j = std::make_unique<callback_job>(
				[]() -> common::VoidResult { return common::ok(); });
			EXPECT_TRUE(j->do_work().is_ok());
		}

		job_slab_allocator::trim_thread_cache();
	});
	worker.join();

	if (!job_slab_allocator::is_bypassed())
	{
		const auto after = job_slab_allocator::get_stats();
		EXPECT_EQ(after.active_slabs, baseline.active_slabs);
	}
}

TEST(JobSlabAllocatorTest, StaticDestructionOrderSafety)
{
	static std::unique_ptr<job> deferred_static_job =
		std::make_unique<callback_job>([]() -> common::VoidResult { return common::ok(); });
	ASSERT_NE(deferred_static_job, nullptr);
	EXPECT_TRUE(deferred_static_job->do_work().is_ok());
}

TEST(JobSlabAllocatorTest, BypassModeMatchesBuildConfig)
{
#if !THREAD_ENABLE_JOB_SLAB_ALLOCATOR || defined(__SANITIZE_ADDRESS__) || THREAD_TEST_HAS_ASAN || \
	THREAD_TEST_HAS_MSAN
	EXPECT_TRUE(job_slab_allocator::is_bypassed());
#else
	EXPECT_FALSE(job_slab_allocator::is_bypassed());
#endif
}

TEST(JobSlabAllocatorTest, ThreadPoolSubmitUsesSlabCleanly)
{
	SlabCacheScopeGuard guard;
	auto pool = create_started_pool(4);

	std::vector<std::function<int()>> tasks;
	tasks.reserve(500);
	for (int i = 0; i < 500; ++i)
	{
		tasks.push_back([i]() { return i * 2; });
	}

	auto results = pool->submit_wait_all<std::function<int()>, int>(std::move(tasks));
	ASSERT_EQ(results.size(), 500u);
	for (int i = 0; i < 500; ++i)
	{
		EXPECT_EQ(results[static_cast<std::size_t>(i)], i * 2);
	}

	EXPECT_TRUE(pool->stop(false).is_ok());
}

TEST(JobSlabAllocatorTest, PinnedObjectDoesNotBlockSlabReuse)
{
	SlabCacheScopeGuard guard;
	job_slab_allocator::trim_thread_cache();
	const auto baseline = job_slab_allocator::get_stats();

	std::thread worker([]() {
		auto pool = create_started_pool(2);

		// Keep one slab-allocated job alive for the whole duration (pinning its slab),
		// then churn 2,000 short-lived jobs across the pool.
		auto pinned = std::make_unique<callback_job>([]() -> common::VoidResult { return common::ok(); });
		ASSERT_NE(pinned, nullptr);

		for (int round = 0; round < 20; ++round)
		{
			constexpr std::size_t kBatch = 100;
			std::atomic<std::size_t> done{0};
			std::mutex m;
			std::condition_variable cv;
			std::vector<std::unique_ptr<job>> batch;
			batch.reserve(kBatch);
			for (std::size_t i = 0; i < kBatch; ++i)
			{
				batch.push_back(std::make_unique<callback_job>(
					[&done, &m, &cv, kBatch]() -> common::VoidResult {
						if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == kBatch)
						{
							std::lock_guard<std::mutex> lock(m);
							cv.notify_one();
						}
						return common::ok();
					}));
			}
			EXPECT_TRUE(pool->enqueue_batch(std::move(batch)).is_ok());
			{
				std::unique_lock<std::mutex> lock(m);
				cv.wait(lock, [&]() { return done.load(std::memory_order_acquire) == kBatch; });
			}
		}

		EXPECT_TRUE(pool->stop(false).is_ok());
		pool.reset();

		if (!job_slab_allocator::is_bypassed())
		{
			const auto mid = job_slab_allocator::get_stats();
			EXPECT_LE(mid.active_slabs, 16u);
		}

		pinned.reset();
		job_slab_allocator::trim_thread_cache();
	});
	worker.join();

	if (!job_slab_allocator::is_bypassed())
	{
		const auto after = job_slab_allocator::get_stats();
		EXPECT_EQ(after.active_slabs, baseline.active_slabs);
	}
}

} // namespace kcenon::thread::test
