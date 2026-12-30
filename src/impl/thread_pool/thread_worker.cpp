// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/thread_worker.h>
#include <kcenon/thread/diagnostics/thread_pool_diagnostics.h>
#include <kcenon/thread/pool_policies/work_stealing_pool_policy.h>

#include <kcenon/thread/utils/formatter.h>

#include <algorithm>
#include <cstdint>
#include <thread>

// Platform-specific CPU pause intrinsics
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
	#include <emmintrin.h>  // For _mm_pause()
#endif

using namespace utility_module;

namespace
{
	inline auto cpu_pause_hint() noexcept -> void
	{
		#if defined(_MSC_VER)
			#if defined(_M_IX86) || defined(_M_X64)
				_mm_pause();
			#elif defined(_M_ARM) || defined(_M_ARM64)
				__yield();
			#else
				std::this_thread::yield();
			#endif
		#elif defined(__GNUC__) || defined(__clang__)
			#if defined(__x86_64__) || defined(__i386__)
				__builtin_ia32_pause();
			#elif defined(__aarch64__) || defined(__arm__)
				__asm__ __volatile__("yield");
			#else
				std::this_thread::yield();
			#endif
		#else
			std::this_thread::yield();
		#endif
	}
} // namespace

/**
 * @file thread_worker.cpp
 * @brief Implementation of worker thread for thread pool execution.
 *
 * This file contains the implementation of the thread_worker class, which represents
 * individual worker threads within a thread pool. Each worker thread continuously
 * processes jobs from a shared job queue until the thread pool is shut down.
 * 
 * Key Features:
 * - Continuous job processing from shared queue
 * - Optional performance timing and logging
 * - Graceful shutdown handling
 * - Error propagation and logging
 * - Job queue association management
 * 
 * Worker Lifecycle:
 * 1. Worker is created and associated with a job queue
 * 2. Worker thread starts and enters continuous work loop
 * 3. Worker dequeues and executes jobs until queue is empty/stopped
 * 4. Worker logs execution results and timing information
 * 5. Worker shuts down gracefully when work is complete
 * 
 * Performance Characteristics:
 * - Low latency job pickup (typically <1µs)
 * - Efficient queue polling with minimal CPU overhead
 * - Optional timing measurements for performance analysis
 */

#if defined(__GNUC__) || defined(__clang__)
	#define KCENON_THREAD_ALWAYS_INLINE [[gnu::always_inline]] inline
	#define KCENON_THREAD_NOINLINE [[gnu::noinline]]
#elif defined(_MSC_VER)
	#define KCENON_THREAD_ALWAYS_INLINE __forceinline
	#define KCENON_THREAD_NOINLINE __declspec(noinline)
#else
	#define KCENON_THREAD_ALWAYS_INLINE inline
	#define KCENON_THREAD_NOINLINE
#endif

namespace kcenon::thread
{
	namespace
	{
		// Non-dereferenceable sentinel placed into current_job_ by inspectors
		// (on_stop_requested / get_current_job_info) under current_job_mutex_.
		inline job* const kInspectingJobSentinel = reinterpret_cast<job*>(std::uintptr_t{1});

		thread_local thread_worker* tls_current_worker = nullptr;
		thread_local thread_pool* tls_current_pool = nullptr;

		struct optional_worker_tls_scope
		{
			bool active;
			thread_worker* prev_worker{nullptr};
			thread_pool* prev_pool{nullptr};

			optional_worker_tls_scope(bool enable, thread_worker* worker, thread_pool* pool) noexcept
				: active(enable)
			{
				if (active) [[unlikely]]
				{
					prev_worker = tls_current_worker;
					prev_pool = tls_current_pool;
					tls_current_worker = worker;
					tls_current_pool = pool;
				}
			}

			~optional_worker_tls_scope()
			{
				if (active) [[unlikely]]
				{
					tls_current_worker = prev_worker;
					tls_current_pool = prev_pool;
				}
			}
		};

		[[nodiscard]] auto calculate_wait_time(std::chrono::steady_clock::time_point now,
		                                       std::chrono::steady_clock::time_point enqueue_time) noexcept
			-> std::chrono::nanoseconds
		{
			if (enqueue_time == std::chrono::steady_clock::time_point{})
			{
				return std::chrono::nanoseconds{0};
			}
			return std::chrono::duration_cast<std::chrono::nanoseconds>(now - enqueue_time);
		}
	} // namespace

	// Initialize static member
	std::atomic<std::size_t> thread_worker::next_worker_id_{0};
	/**
	 * @brief Constructs a worker thread with optional timing capabilities.
	 *
	 * Implementation details:
	 * - Inherits from thread_base to get thread management functionality
	 * - Sets descriptive name "thread_worker" for debugging and logging
	 * - Initializes timing flag for optional performance measurement
	 * - Job queue is not set initially (must be set before starting work)
	 * - Stores thread context for logging and monitoring
	 * - Creates a cancellation token for job cancellation support
	 *
	 * Performance Timing:
	 * - When enabled, measures execution time for each job
	 * - Uses high_resolution_clock for precise measurements
	 * - Minimal overhead when disabled (single boolean check)
	 *
	 * @param use_time_tag If true, enables timing measurements for job execution
	 * @param context Thread context providing logging and monitoring services
	 */
	thread_worker::thread_worker(const bool& use_time_tag, const thread_context& context)
		: thread_base("thread_worker"),
		  worker_id_(next_worker_id_.fetch_add(1)),
		  use_time_tag_(use_time_tag),
		  job_queue_(nullptr),
		  context_(context),
		  worker_cancellation_token_(cancellation_token::create_empty()),
		  current_job_(nullptr)
	{
	}

	/**
	 * @brief Destroys the worker thread.
	 * 
	 * Implementation details:
	 * - Base class destructor handles thread shutdown
	 * - No manual cleanup required due to RAII design
	 * - Shared pointer to job queue is automatically released
	 */
	struct thread_worker::stealing_context
	{
		std::shared_ptr<lockfree::work_stealing_deque<job*>> local_deque;
		std::atomic<lockfree::work_stealing_deque<job*>*> local_deque_raw{nullptr};
		std::atomic<thread_pool*> owner_pool{nullptr};
		std::atomic<bool> immediate_stop_requested{false};
		std::function<std::size_t(std::size_t, std::vector<job*>&, std::size_t)> steal_batch_function;
		std::shared_ptr<detail::work_stealing_shared_state> work_stealing_state;

		// Worker-thread cached copies synchronized via queue_generation_
		worker_policy cached_policy;
		std::shared_ptr<lockfree::work_stealing_deque<job*>> cached_local_deque;
		std::function<job*(std::size_t)> cached_steal_fn;
		std::function<std::size_t(std::size_t, std::vector<job*>&, std::size_t)> cached_steal_batch_fn;
		std::shared_ptr<detail::work_stealing_shared_state> cached_ws_state;
		std::vector<job*> steal_scratch;
	};

	thread_worker::~thread_worker(void)
	{
		if (stealing_ != nullptr) [[unlikely]]
		{
			(void)stop();
			(void)drain_local_deque();
		}
	}

	/**
	 * @brief Associates this worker with a job queue for processing.
	 *
	 * Implementation details:
	 * - Stores shared pointer to enable job dequeuing
	 * - Thread-safe queue replacement with proper synchronization
	 * - Waits for current job completion before replacing queue
	 * - Multiple workers can share the same job queue
	 *
	 * Queue Replacement Synchronization:
	 * - Acquires mutex to prevent concurrent do_work() access
	 * - Sets replacement flag to prevent new job processing
	 * - Waits for current job to complete (current_job_ == nullptr)
	 * - Replaces queue pointer atomically
	 * - Notifies worker thread to resume
	 *
	 * Thread Safety:
	 * - Safe to call from any thread
	 * - Coordinates with do_work() via mutex and condition variable
	 * - Prevents use-after-free during queue replacement
	 *
	 * @param job_queue Shared pointer to the job queue for this worker
	 */
	auto thread_worker::replace_queue(
		std::shared_ptr<job_queue> next_queue,
		std::shared_ptr<pool_queue_adapter_interface> next_adapter) -> void
	{
		std::shared_ptr<kcenon::thread::job_queue> old_queue;
		std::shared_ptr<pool_queue_adapter_interface> old_adapter;

		{
			std::unique_lock<std::mutex> lock(queue_mutex_);

			// Signal that queue replacement is in progress
			queue_being_replaced_ = true;
			queue_replacement_pending_.store(true, std::memory_order_seq_cst);

			// Wait for current job to complete
			// Predicate ensures we don't proceed while a job is executing
			queue_cv_.wait(lock, [this] {
				return current_job_.load(std::memory_order_seq_cst) == nullptr;
			});

			// Save old backend so we can wake any blocked dequeue() calls
			old_queue = std::move(job_queue_);
			old_adapter = std::move(queue_adapter_);

			// Replace the backend pointer
			job_queue_ = std::move(next_queue);
			queue_adapter_ = std::move(next_adapter);
			queue_generation_.fetch_add(1, std::memory_order_release);

			// Clear replacement flag
			queue_being_replaced_ = false;
			queue_replacement_pending_.store(false, std::memory_order_release);

			// Notify worker thread that replacement is complete
			queue_cv_.notify_all();
		}

		// Stop the old backend outside the lock to wake any worker thread
		// blocked on dequeue().
		if (old_queue)
		{
			old_queue->stop();
		}
		else if (old_adapter)
		{
			old_adapter->stop();
		}
	}

	auto thread_worker::set_job_queue(std::shared_ptr<job_queue> job_queue) -> void
	{
		replace_queue(std::move(job_queue), nullptr);
	}

	auto thread_worker::set_queue_adapter(std::shared_ptr<pool_queue_adapter_interface> adapter) -> void
	{
		if (adapter != nullptr)
		{
			if (auto jq = adapter->get_job_queue(); jq != nullptr)
			{
				set_job_queue(std::move(jq));
				return;
			}
		}
		replace_queue(nullptr, std::move(adapter));
	}

	/**
	 * @brief Sets the thread context for this worker.
	 * 
	 * Implementation details:
	 * - Stores the context for use in logging and monitoring
	 * - Should be called before starting the worker thread
	 * - Context provides access to optional services
	 * 
	 * @param context Thread context with logging and monitoring services
	 */
auto thread_worker::set_context(const thread_context& context) -> void
{
	context_ = context;
}

void thread_worker::set_metrics(std::shared_ptr<metrics::ThreadPoolMetrics> metrics)
{
	metrics_ = std::move(metrics);
}

void thread_worker::set_diagnostics(diagnostics::thread_pool_diagnostics* diag)
{
	diagnostics_.store(diag, std::memory_order_release);
}

void thread_worker::set_diagnostics_sample_rate(std::uint32_t rate)
{
	diagnostics_sample_rate_.store((rate > 0) ? rate : 1, std::memory_order_relaxed);
}

void thread_worker::set_pool_worker_count(std::size_t count) noexcept
{
	pool_worker_count_.store(count > 0 ? count : 1, std::memory_order_relaxed);
}

void thread_worker::set_policy(const worker_policy& policy)
{
	std::lock_guard<std::mutex> lock(queue_mutex_);
	policy_ = policy;

	if (policy_.enable_work_stealing || stealing_ != nullptr)
	{
		if (!stealing_)
		{
			stealing_ = std::make_unique<stealing_context>();
		}
		if (policy_.enable_work_stealing && !stealing_->local_deque)
		{
			stealing_->local_deque = std::make_shared<lockfree::work_stealing_deque<job*>>();
			stealing_->local_deque_raw.store(stealing_->local_deque.get(), std::memory_order_release);
		}
		queue_generation_.fetch_add(1, std::memory_order_release);
		stealing_ptr_.store(stealing_.get(), std::memory_order_release);
	}
}

const worker_policy& thread_worker::get_policy() const
{
	return policy_;
}

lockfree::work_stealing_deque<job*>* thread_worker::get_local_deque() noexcept
{
	auto* sc = stealing_ptr_.load(std::memory_order_acquire);
	return sc ? sc->local_deque_raw.load(std::memory_order_acquire) : nullptr;
}

std::shared_ptr<lockfree::work_stealing_deque<job*>> thread_worker::get_local_deque_shared() const
{
	auto* sc = stealing_ptr_.load(std::memory_order_acquire);
	if (sc == nullptr || sc->local_deque_raw.load(std::memory_order_acquire) == nullptr)
	{
		return nullptr;
	}
	std::lock_guard<std::mutex> lock(queue_mutex_);
	return stealing_ ? stealing_->local_deque : nullptr;
}

void thread_worker::set_owner_pool(thread_pool* pool) noexcept
{
	if (pool == nullptr && stealing_ptr_.load(std::memory_order_acquire) == nullptr)
	{
		return;
	}
	std::lock_guard<std::mutex> lock(queue_mutex_);
	if (!stealing_)
	{
		if (pool == nullptr)
		{
			return;
		}
		stealing_ = std::make_unique<stealing_context>();
	}
	stealing_->owner_pool.store(pool, std::memory_order_release);
	queue_generation_.fetch_add(1, std::memory_order_release);
	stealing_ptr_.store(stealing_.get(), std::memory_order_release);
}

void thread_worker::set_steal_function(std::function<job*(std::size_t)> steal_fn)
{
	std::lock_guard<std::mutex> lock(queue_mutex_);
	steal_function_ = std::move(steal_fn);
	if (steal_function_ || stealing_ != nullptr)
	{
		if (!stealing_)
		{
			stealing_ = std::make_unique<stealing_context>();
		}
		queue_generation_.fetch_add(1, std::memory_order_release);
		stealing_ptr_.store(stealing_.get(), std::memory_order_release);
	}
}

void thread_worker::set_steal_batch_function(
	std::function<std::size_t(std::size_t, std::vector<job*>&, std::size_t)> steal_batch_fn)
{
	if (!steal_batch_fn && stealing_ptr_.load(std::memory_order_acquire) == nullptr)
	{
		return;
	}
	std::lock_guard<std::mutex> lock(queue_mutex_);
	if (!steal_batch_fn && stealing_ == nullptr)
	{
		return;
	}
	if (!stealing_)
	{
		stealing_ = std::make_unique<stealing_context>();
	}
	stealing_->steal_batch_function = std::move(steal_batch_fn);
	queue_generation_.fetch_add(1, std::memory_order_release);
	stealing_ptr_.store(stealing_.get(), std::memory_order_release);
}

void thread_worker::set_work_stealing_state(
	std::shared_ptr<detail::work_stealing_shared_state> state)
{
	if (!state && stealing_ptr_.load(std::memory_order_acquire) == nullptr)
	{
		return;
	}
	std::lock_guard<std::mutex> lock(queue_mutex_);
	if (!state && stealing_ == nullptr)
	{
		return;
	}
	if (!stealing_)
	{
		stealing_ = std::make_unique<stealing_context>();
	}
	stealing_->work_stealing_state = std::move(state);
	queue_generation_.fetch_add(1, std::memory_order_release);
	stealing_ptr_.store(stealing_.get(), std::memory_order_release);
}

bool thread_worker::has_custom_steal_function() const
{
	if (stealing_ptr_.load(std::memory_order_acquire) == nullptr)
	{
		return false;
	}
	std::lock_guard<std::mutex> lock(queue_mutex_);
	return static_cast<bool>(steal_function_);
}

bool thread_worker::has_stealing_context() const noexcept
{
	return stealing_ptr_.load(std::memory_order_relaxed) != nullptr;
}

void thread_worker::request_immediate_stop() noexcept
{
	if (auto* sc = stealing_ptr_.load(std::memory_order_acquire))
	{
		sc->immediate_stop_requested.store(true, std::memory_order_release);
	}
}

auto thread_worker::drain_local_deque() noexcept -> std::size_t
{
	auto* sc = stealing_ptr_.load(std::memory_order_acquire);
	if (sc == nullptr || sc->local_deque_raw.load(std::memory_order_acquire) == nullptr)
	{
		return 0;
	}

	std::shared_ptr<lockfree::work_stealing_deque<job*>> deque;
	{
		std::lock_guard<std::mutex> lock(queue_mutex_);
		if (stealing_)
		{
			deque = stealing_->local_deque;
		}
	}
	if (!deque)
	{
		return 0;
	}

	std::size_t drained = 0;
	while (auto item = deque->pop())
	{
		std::unique_ptr<job> owned(*item);
		++drained;
	}
	return drained;
}

bool thread_worker::is_local_push_enabled() const noexcept
{
	auto* sc = stealing_ptr_.load(std::memory_order_relaxed);
	if (!sc || !sc->cached_policy.enable_work_stealing || !sc->cached_local_deque)
	{
		return false;
	}
	if (sc->cached_ws_state &&
	    !sc->cached_ws_state->enabled.load(std::memory_order_relaxed))
	{
		return false;
	}
	return true;
}

auto thread_worker::current_worker() noexcept -> thread_worker*
{
	return tls_current_worker;
}

auto thread_worker::current_pool() noexcept -> thread_pool*
{
	return tls_current_pool;
}

std::unique_ptr<job> thread_worker::try_get_job()
{
	// Fallback to global queue (and local deque when configured)
	std::lock_guard<std::mutex> lock(queue_mutex_);
	if (policy_.enable_work_stealing && stealing_ && stealing_->local_deque)
	{
		auto local_result = stealing_->local_deque->pop();
		if (local_result.has_value())
		{
			return std::unique_ptr<job>(*local_result);
		}
	}
	if (job_queue_ != nullptr)
	{
		auto dequeue_result = job_queue_->try_dequeue();
		if (dequeue_result.is_ok())
		{
			return std::move(dequeue_result.value());
		}
		return nullptr;
	}

	if (queue_adapter_ != nullptr)
	{
		auto dequeue_result = queue_adapter_->try_dequeue();
		if (dequeue_result.is_ok())
		{
			return std::move(dequeue_result.value());
		}
	}

	return nullptr;
}

std::unique_ptr<job> thread_worker::try_steal_work()
{
	if (!policy_.enable_work_stealing || !steal_function_)
	{
		return nullptr;
	}

	// Spin briefly with CPU pause hints before sleeping on backoff to keep
	// work-stealing responsive without immediate context-switch penalties.
	for (std::size_t attempt = 0; attempt < policy_.max_steal_attempts; ++attempt)
	{
		job* stolen = steal_function_(worker_id_);
		if (stolen != nullptr)
		{
			return std::unique_ptr<job>(stolen);
		}

		if (attempt + 1 < policy_.max_steal_attempts)
		{
			if (attempt < 2)
			{
				cpu_pause_hint();
			}
			else
			{
				const auto shift = std::min<std::size_t>(attempt - 2, 10);
				auto backoff = policy_.steal_backoff * (std::size_t{1} << shift);
				std::this_thread::sleep_for(backoff);
			}
		}
	}

	return nullptr;
}

	/**
	 * @brief Gets the thread context for this worker.
	 * 
	 * @return The thread context providing access to logging and monitoring services
	 */
	auto thread_worker::get_context(void) const -> const thread_context&
	{
		return context_;
	}

	/**
	 * @brief Determines if the worker should continue processing jobs.
	 *
	 * Implementation details:
	 * - Used by thread_base to control the work loop
	 * - Returns false if no job queue is set (prevents infinite loop)
	 * - Returns true while queue is not stopped (even if empty)
	 * - Actual job waiting is handled by non-blocking polling in do_work()
	 * - Thread-safe operation (job_queue methods are thread-safe)
	 *
	 * Work Loop Control:
	 * - Worker continues until queue is explicitly stopped
	 * - Empty queue does NOT cause worker exit - do_work() will poll for jobs
	 * - This prevents premature worker termination before jobs arrive
	 * - Worker exits gracefully only when queue is stopped
	 *
	 * Design Rationale - Solving the Two-Level Condition Variable Problem:
	 * - Thread_base waits on its own condition variable (worker_condition_)
	 * - Job_queue notifies its own condition variable (different object!)
	 * - If should_continue_work() returns false on empty queue:
	 *   1. thread_base waits on worker_condition_
	 *   2. job enqueue notifies job_queue's condition variable
	 *   3. Worker never wakes up - deadlock situation
	 *
	 * - By returning true until stopped, worker enters do_work() immediately
	 * - do_work() uses non-blocking try_dequeue() with polling
	 * - This completely avoids the two-level CV problem
	 * - CPU overhead is minimal due to sleep between polling attempts
	 *
	 * Shutdown Safety:
	 * - thread_pool::stop() can call operations in any order without race conditions
	 * - Queue stop sets is_stopped() = true (atomic operation)
	 * - Worker sees stopped flag and exits cleanly
	 * - No dependency on operation ordering
	 *
	 * Thread Safety:
	 * - Synchronizes access to job_queue_ with queue_mutex_
	 * - Prevents race conditions with set_job_queue() and do_work()
	 * - Uses lock_guard for RAII-based exception safety
	 * - Mutex marked mutable to allow locking in const method
	 *
	 * @return true if worker should continue processing, false to exit
	 */
	auto thread_worker::should_continue_work() const -> bool
	{
		// Synchronize access to job_queue_ / queue_adapter_ with set_job_queue(), set_queue_adapter(), and do_work()
		std::lock_guard<std::mutex> lock(queue_mutex_);

		if (stealing_ != nullptr) [[unlikely]]
		{
			if (stealing_->immediate_stop_requested.load(std::memory_order_acquire))
			{
				return false;
			}
			if (stealing_->local_deque && !stealing_->local_deque->empty())
			{
				return true;
			}
		}

		if (job_queue_ != nullptr)
		{
			// Continue while queue is not stopped - do_work() handles waiting for jobs
			return !job_queue_->is_stopped();
		}

		if (queue_adapter_ != nullptr)
		{
			// Allow graceful draining when stop(false) leaves queued work behind;
			// stop(true) clears the queue first so empty() becomes true immediately.
			return !queue_adapter_->is_stopped() || !queue_adapter_->empty();
		}

		return false;
	}

	auto thread_worker::before_start() -> common::VoidResult
	{
		if (auto* sc = stealing_ptr_.load(std::memory_order_acquire))
		{
			sc->immediate_stop_requested.store(false, std::memory_order_release);
		}
		std::lock_guard<std::mutex> lock(queue_mutex_);
		if (!is_stop_requested() && (worker_cancellation_token_.is_empty() || worker_cancellation_token_.is_cancelled()))
		{
			worker_cancellation_token_ = cancellation_token::create();
		}
		return common::ok();
	}

	auto thread_worker::after_stop() -> common::VoidResult
	{
		worker_cached_queue_.reset();
		worker_cached_adapter_.reset();
		if (stealing_ != nullptr)
		{
			stealing_->cached_local_deque.reset();
			stealing_->cached_steal_fn = nullptr;
			stealing_->cached_steal_batch_fn = nullptr;
			stealing_->cached_ws_state.reset();
			stealing_->steal_scratch.clear();
		}
		worker_cached_generation_ = 0;
		worker_cached_token_ = cancellation_token::create_empty();
		return common::ok();
	}

	/**
	 * @brief Executes a single work cycle by processing one job from the queue.
	 *
	 * Implementation details:
	 * - Uses non-blocking try_dequeue() to avoid condition variable deadlock
	 * - Polls the queue with minimal CPU overhead via short sleep intervals
	 * - Validates job pointer before execution
	 * - Optionally measures execution timing for performance analysis
	 * - Associates job with queue for potential re-submission
	 * - Logs execution results with appropriate detail level
	 *
	 * Job Processing Workflow:
	 * 1. Validate job queue availability
	 * 2. Attempt non-blocking dequeue of next job
	 * 3. If queue is empty: sleep briefly and return (will be called again)
	 * 4. Validate dequeued job pointer
	 * 5. Optionally record start time for measurement
	 * 6. Associate job with queue for context
	 * 7. Execute job's do_work() method
	 * 8. Handle execution errors with detailed logging
	 * 9. Log successful completion with timing info if enabled
	 *
	 * Hybrid Wait Strategy:
	 * - Phase 1: Bounded spin (16 iterations) with CPU pause hints for fast pickup
	 * - Phase 2: Blocking dequeue() on job_queue's condition_variable
	 * - Wakes immediately on enqueue (notify_one) or stop (notify_all)
	 * - should_continue_work() determines when to exit (on queue stop)
	 *
	 * Performance Characteristics:
	 * - Sub-microsecond pickup when jobs arrive during spin phase
	 * - Near-zero idle CPU usage (CV blocking, not polling)
	 * - Immediate wake-up on enqueue (<100μs vs previous 10ms floor)
	 * - No busy-waiting overhead when idle
	 *
	 * Error Handling:
	 * - Missing job queue: Returns resource allocation error
	 * - Empty queue: Returns success after brief sleep (normal polling)
	 * - Null job pointer: Returns job invalid error
	 * - Job execution failure: Returns execution failed error with details
	 *
	 * Performance Measurements:
	 * - High-resolution timing when use_time_tag_ is enabled
	 * - Nanosecond precision for accurate profiling
	 * - Minimal overhead when timing is disabled
	 *
	 * Logging Behavior:
	 * - Standard success message when timing is disabled
	 * - Timestamped success message when timing is enabled
	 * - Error details are propagated up the call stack
	 *
	 * @return result_void indicating success or detailed error information
	 */
	KCENON_THREAD_ALWAYS_INLINE auto thread_worker::execute_job_item(
		std::unique_ptr<job>& current_job,
		const cancellation_token& local_worker_token,
		bool log_debug,
		bool has_monitoring,
		std::optional<common::VoidResult>& last_error) -> void
	{
		if (current_job == nullptr)
		{
			if (!last_error.has_value())
			{
				last_error = common::error_info{
					static_cast<int>(error_code::job_invalid),
					"error executing job: nullptr",
					"thread_system"
				};
			}
			return;
		}

		// Clears current_job_ lock-free via sentinel CAS in the common path; falls back to
		// current_job_mutex_ only if an inspector holds kInspectingJobSentinel, and notifies
		// set_job_queue() only when queue replacement is pending (Issue #225/#771/#814).
		struct current_job_guard
		{
			thread_worker& worker;
			std::unique_ptr<job>& owned_job;
			job* expected_job{nullptr};
			bool released{false};

			void release()
			{
				if (released)
				{
					return;
				}
				released = true;

				job* expected = expected_job;
				if (!worker.current_job_.compare_exchange_strong(
				        expected, nullptr,
				        std::memory_order_seq_cst,
				        std::memory_order_acquire))
				{
					std::lock_guard<std::mutex> inspect_lock(worker.current_job_mutex_);
					worker.current_job_.store(nullptr, std::memory_order_seq_cst);
				}

				owned_job.reset();

				if (worker.queue_replacement_pending_.load(std::memory_order_seq_cst))
				{
					std::lock_guard<std::mutex> lock(worker.queue_mutex_);
					if (worker.queue_being_replaced_)
					{
						worker.queue_cv_.notify_all();
					}
				}
			}

			~current_job_guard() { release(); }
		};

		auto* diag = diagnostics_.load(std::memory_order_acquire);
		const bool should_trace = diag
			&& diag->is_tracing_enabled()
			&& (++diagnostics_counter_ % diagnostics_sample_rate_.load(std::memory_order_relaxed) == 0);
		const bool need_timing = use_time_tag_ || should_trace;

		std::uint64_t job_id = 0;
		std::chrono::steady_clock::time_point enqueue_time;
		std::string job_name;
		if (should_trace || log_debug)
		{
			job_name = current_job->get_name();
		}

		if (should_trace)
		{
			job_id = current_job->get_job_id();
			enqueue_time = current_job->get_enqueue_time();

			diagnostics::job_execution_event dequeued_event;
			dequeued_event.job_id = job_id;
			dequeued_event.job_name = job_name;
			dequeued_event.type = diagnostics::event_type::dequeued;
			dequeued_event.timestamp = std::chrono::steady_clock::now();
			dequeued_event.system_timestamp = std::chrono::system_clock::now();
			dequeued_event.thread_id = std::this_thread::get_id();
			dequeued_event.worker_id = worker_id_;
			dequeued_event.wait_time = calculate_wait_time(dequeued_event.timestamp, enqueue_time);
			diag->record_event(dequeued_event);
		}

		std::chrono::steady_clock::time_point job_start;
		if (need_timing)
		{
			job_start = std::chrono::steady_clock::now();
			current_job_start_time_ = job_start;
		}

		if (!current_job->has_cancellation_token())
		{
			current_job->set_cancellation_token(local_worker_token);
		}

		job* const raw_job = current_job.get();
		current_job_.store(raw_job, std::memory_order_release);
		current_job_guard job_guard{*this, current_job, raw_job};

		if (should_trace)
		{
			diagnostics::job_execution_event started_event;
			started_event.job_id = job_id;
			started_event.job_name = job_name;
			started_event.type = diagnostics::event_type::started;
			started_event.timestamp = job_start;
			started_event.system_timestamp = std::chrono::system_clock::now();
			started_event.thread_id = std::this_thread::get_id();
			started_event.worker_id = worker_id_;
			started_event.wait_time = calculate_wait_time(job_start, enqueue_time);
			diag->record_event(started_event);
		}

		auto work_result = [&current_job]() -> common::VoidResult
		{
			try
			{
				return current_job->do_work();
			}
			catch (const std::exception& e)
			{
				return common::error_info{
					static_cast<int>(error_code::job_execution_failed),
					formatter::format("unhandled exception: {}", e.what()),
					"thread_system"
				};
			}
			catch (...)
			{
				return common::error_info{
					static_cast<int>(error_code::job_execution_failed),
					"unhandled exception of unknown type",
					"thread_system"
				};
			}
		}();

		std::uint64_t execution_duration_ns = 0;
		std::chrono::steady_clock::time_point job_end;
		if (need_timing)
		{
			job_end = std::chrono::steady_clock::now();
			execution_duration_ns = static_cast<std::uint64_t>(
				std::chrono::duration_cast<std::chrono::nanoseconds>(
					job_end - job_start).count());
		}

		job_guard.release();

		if (work_result.is_err())
		{
			jobs_failed_.fetch_add(1, std::memory_order_relaxed);

			if (should_trace)
			{
				diagnostics::job_execution_event failed_event;
				failed_event.job_id = job_id;
				failed_event.job_name = job_name;
				failed_event.type = diagnostics::event_type::failed;
				failed_event.timestamp = job_end;
				failed_event.system_timestamp = std::chrono::system_clock::now();
				failed_event.thread_id = std::this_thread::get_id();
				failed_event.worker_id = worker_id_;
				failed_event.wait_time = calculate_wait_time(job_start, enqueue_time);
				failed_event.execution_time = std::chrono::nanoseconds(execution_duration_ns);
				failed_event.error_code = work_result.error().code;
				failed_event.error_message = work_result.error().message;
				diag->record_event(failed_event);
			}

			if (metrics_)
			{
				metrics_->record_execution(0, false);
			}

			last_error = common::error_info{
				static_cast<int>(error_code::job_execution_failed),
				formatter::format("error executing job: {}", work_result.error().message),
				"thread_system"
			};
			return;
		}

		jobs_completed_.fetch_add(1, std::memory_order_relaxed);

		if (should_trace)
		{
			diagnostics::job_execution_event completed_event;
			completed_event.job_id = job_id;
			completed_event.job_name = job_name;
			completed_event.type = diagnostics::event_type::completed;
			completed_event.timestamp = job_end;
			completed_event.system_timestamp = std::chrono::system_clock::now();
			completed_event.thread_id = std::this_thread::get_id();
			completed_event.worker_id = worker_id_;
			completed_event.wait_time = calculate_wait_time(job_start, enqueue_time);
			completed_event.execution_time = std::chrono::nanoseconds(execution_duration_ns);
			diag->record_event(completed_event);
		}

		if (log_debug)
		{
			if (!use_time_tag_)
			{
				context_.log(common::interfaces::log_level::debug,
				            formatter::format("job executed successfully: {} on thread_worker",
				                            job_name));
			}
			else
			{
				context_.log(common::interfaces::log_level::debug,
				            formatter::format("job executed successfully: {} on thread_worker ({}ns)",
				                            job_name, execution_duration_ns));
			}
		}

		if (use_time_tag_ && has_monitoring)
		{
			common::interfaces::worker_metrics wmetrics(worker_id_);
			wmetrics.jobs_processed.value = 1;
			wmetrics.total_processing_time_ns.value = static_cast<double>(execution_duration_ns);
			context_.update_worker_metrics(worker_id_, wmetrics);
		}

		if (metrics_)
		{
			metrics_->record_execution(execution_duration_ns, true);
		}
	}

	KCENON_THREAD_NOINLINE auto thread_worker::do_work_with_stealing(stealing_context* sc) -> common::VoidResult
	{
		const auto current_gen = queue_generation_.load(std::memory_order_acquire);
		if ((worker_cached_queue_ == nullptr && worker_cached_adapter_ == nullptr) ||
		    current_gen != worker_cached_generation_ ||
		    worker_cached_token_.is_empty())
		{
			std::lock_guard<std::mutex> lock(queue_mutex_);
			if (job_queue_ == nullptr && queue_adapter_ == nullptr)
			{
				return common::error_info{
					static_cast<int>(error_code::resource_allocation_failed),
					"there is no job_queue",
					"thread_system"
				};
			}
			worker_cached_queue_ = job_queue_;
			worker_cached_adapter_ = queue_adapter_;
			sc->cached_policy = policy_;
			sc->cached_local_deque = sc->local_deque;
			sc->cached_steal_fn = steal_function_;
			sc->cached_steal_batch_fn = sc->steal_batch_function;
			sc->cached_ws_state = sc->work_stealing_state;
			worker_cached_generation_ = queue_generation_.load(std::memory_order_acquire);
			if (worker_cancellation_token_.is_empty() && !is_stop_requested())
			{
				worker_cancellation_token_ = cancellation_token::create();
			}
			worker_cached_token_ = worker_cancellation_token_;
		}

		if (sc->immediate_stop_requested.load(std::memory_order_acquire))
		{
			return common::ok();
		}

		const std::shared_ptr<job_queue>& local_queue = worker_cached_queue_;
		const std::shared_ptr<pool_queue_adapter_interface>& local_adapter = worker_cached_adapter_;
		const cancellation_token& local_worker_token = worker_cached_token_;

		const bool ws_active = sc->cached_policy.enable_work_stealing &&
		                       sc->cached_local_deque != nullptr &&
		                       (!sc->cached_ws_state ||
		                        sc->cached_ws_state->enabled.load(std::memory_order_relaxed));

		constexpr std::size_t kBatchSize = 8;
		constexpr std::size_t kStealBatch = 4;
		const std::size_t worker_count = pool_worker_count_.load(std::memory_order_relaxed);
		batch_buffer_.clear();
		if (batch_buffer_.capacity() < kBatchSize)
		{
			batch_buffer_.reserve(kBatchSize);
		}
		struct batch_buffer_guard
		{
			std::vector<std::unique_ptr<job>>& buffer;
			~batch_buffer_guard() { buffer.clear(); }
		} buffer_guard{batch_buffer_};

		auto notify_peer_waiter = [&]() noexcept -> void
		{
			if (local_queue != nullptr)
			{
				local_queue->notify_waiter();
			}
			else if (local_adapter != nullptr)
			{
				local_adapter->notify_waiter();
			}
		};

		auto pop_local_job = [&]() -> bool
		{
			if (!sc->cached_local_deque)
			{
				return false;
			}
			auto local_result = sc->cached_local_deque->pop();
			if (local_result.has_value())
			{
				if (sc->cached_ws_state)
				{
					sc->cached_ws_state->local_pops.fetch_add(1, std::memory_order_relaxed);
				}
				batch_buffer_.push_back(std::unique_ptr<job>(*local_result));
				return true;
			}
			return false;
		};

		auto spill_surplus_to_local = [&]() -> void
		{
			if (!ws_active || batch_buffer_.size() <= 1 || worker_count <= 1)
			{
				return;
			}
			for (std::size_t i = 1; i < batch_buffer_.size(); ++i)
			{
				if (batch_buffer_[i] != nullptr)
				{
					sc->cached_local_deque->push(batch_buffer_[i].release());
				}
			}
			batch_buffer_.resize(1);
			notify_peer_waiter();
		};

		auto try_steal_work_batch = [&](std::vector<std::unique_ptr<job>>& out, bool allow_backoff) -> bool
		{
			if (!ws_active)
			{
				return false;
			}

			if (sc->cached_steal_batch_fn)
			{
				if (sc->steal_scratch.capacity() < kStealBatch)
				{
					sc->steal_scratch.reserve(kStealBatch);
				}
				const std::size_t max_attempts = allow_backoff
					? std::max<std::size_t>(1, sc->cached_policy.max_steal_attempts)
					: 1;
				for (std::size_t attempt = 0; attempt < max_attempts; ++attempt)
				{
					sc->steal_scratch.clear();
					const std::size_t stolen =
						sc->cached_steal_batch_fn(worker_id_, sc->steal_scratch, kStealBatch);
					if (stolen > 0 && !sc->steal_scratch.empty())
					{
						out.push_back(std::unique_ptr<job>(sc->steal_scratch[0]));
						for (std::size_t i = 1; i < sc->steal_scratch.size(); ++i)
						{
							if (sc->steal_scratch[i] != nullptr)
							{
								sc->cached_local_deque->push(sc->steal_scratch[i]);
							}
						}
						if (sc->steal_scratch.size() > 1)
						{
							notify_peer_waiter();
						}
						sc->steal_scratch.clear();
						return true;
					}

					const bool stopped = sc->immediate_stop_requested.load(std::memory_order_relaxed) ||
					                     (local_queue ? local_queue->is_stopped()
					                                  : local_adapter->is_stopped());
					if (stopped)
					{
						return false;
					}

					if (allow_backoff && attempt + 1 < max_attempts)
					{
						if (attempt < 2)
						{
							cpu_pause_hint();
						}
						else if (sc->cached_policy.steal_backoff > std::chrono::microseconds::zero())
						{
							const auto shift = std::min<std::size_t>(attempt - 2, 10);
							const auto backoff = sc->cached_policy.steal_backoff * (std::size_t{1} << shift);
							std::this_thread::sleep_for(backoff);
						}
					}
				}
				return false;
			}

			if (sc->cached_steal_fn)
			{
				const std::size_t max_attempts = allow_backoff
					? std::max<std::size_t>(1, sc->cached_policy.max_steal_attempts)
					: 1;
				for (std::size_t attempt = 0; attempt < max_attempts; ++attempt)
				{
					job* stolen = sc->cached_steal_fn(worker_id_);
					if (stolen != nullptr)
					{
						out.push_back(std::unique_ptr<job>(stolen));
						return true;
					}
					const bool stopped = sc->immediate_stop_requested.load(std::memory_order_relaxed) ||
					                     (local_queue ? local_queue->is_stopped()
					                                  : local_adapter->is_stopped());
					if (stopped)
					{
						return false;
					}
					if (allow_backoff && attempt + 1 < max_attempts)
					{
						if (attempt < 2)
						{
							cpu_pause_hint();
						}
						else if (sc->cached_policy.steal_backoff > std::chrono::microseconds::zero())
						{
							const auto shift = std::min<std::size_t>(attempt - 2, 10);
							const auto backoff = sc->cached_policy.steal_backoff * (std::size_t{1} << shift);
							std::this_thread::sleep_for(backoff);
						}
					}
				}
			}

			return false;
		};

		auto fetch_initial_work = [&]() -> bool
		{
			if (local_queue == nullptr)
			{
				if (ws_active)
				{
					if (pop_local_job())
					{
						return true;
					}
					if (local_adapter->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
					{
						spill_surplus_to_local();
						return true;
					}
					if (try_steal_work_batch(batch_buffer_, true))
					{
						return true;
					}
					is_idle_.store(true, std::memory_order_relaxed);
					auto waited = local_adapter->dequeue_wait_for(sc->cached_policy.idle_sleep_duration);
					if (waited.is_ok())
					{
						batch_buffer_.push_back(std::move(waited.value()));
						return true;
					}
					if (!local_adapter->is_stopped() &&
					    !sc->immediate_stop_requested.load(std::memory_order_acquire) &&
					    try_steal_work_batch(batch_buffer_, false))
					{
						return true;
					}
					return false;
				}

				if (pop_local_job())
				{
					return true;
				}
				if (local_adapter->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
				{
					return true;
				}
				is_idle_.store(true, std::memory_order_relaxed);
				auto dequeue_result = local_adapter->dequeue();
				if (dequeue_result.is_ok())
				{
					batch_buffer_.push_back(std::move(dequeue_result.value()));
					return true;
				}
				return false;
			}

			if (ws_active)
			{
				if (pop_local_job())
				{
					return true;
				}
				if (local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
				{
					spill_surplus_to_local();
					return true;
				}
				if (try_steal_work_batch(batch_buffer_, true))
				{
					return true;
				}
				is_idle_.store(true, std::memory_order_relaxed);
				auto waited = local_queue->dequeue_wait_for(sc->cached_policy.idle_sleep_duration);
				if (waited.is_ok())
				{
					batch_buffer_.push_back(std::move(waited.value()));
					return true;
				}
				if (!local_queue->is_stopped() &&
				    !sc->immediate_stop_requested.load(std::memory_order_acquire) &&
				    try_steal_work_batch(batch_buffer_, false))
				{
					return true;
				}
				return false;
			}

			if (pop_local_job())
			{
				return true;
			}
			if (local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
			{
				return true;
			}
			is_idle_.store(true, std::memory_order_relaxed);
			auto dequeue_result = local_queue->dequeue();
			if (dequeue_result.is_ok())
			{
				batch_buffer_.push_back(std::move(dequeue_result.value()));
				return true;
			}
			return false;
		};

		if (!fetch_initial_work())
		{
			return common::ok();
		}

		const auto burst_start = std::chrono::steady_clock::now();
		{
			const auto state_since = get_state_since();
			if (is_idle_.load(std::memory_order_relaxed))
			{
				const auto idle_duration = std::chrono::duration_cast<std::chrono::nanoseconds>(
					burst_start - state_since);
				total_idle_time_ns_.fetch_add(
					static_cast<std::uint64_t>(idle_duration.count()),
					std::memory_order_relaxed);
			}
			is_idle_.store(false, std::memory_order_relaxed);
			state_since_rep_.store(burst_start.time_since_epoch().count(), std::memory_order_release);
			current_job_start_time_ = burst_start;
		}

		struct burst_state_guard
		{
			thread_worker& worker;
			std::chrono::steady_clock::time_point start;

			~burst_state_guard()
			{
				const auto end_now = std::chrono::steady_clock::now();
				const auto busy_duration = std::chrono::duration_cast<std::chrono::nanoseconds>(
					end_now - start);
				worker.total_busy_time_ns_.fetch_add(
					static_cast<std::uint64_t>(busy_duration.count()),
					std::memory_order_relaxed);
				worker.is_idle_.store(true, std::memory_order_relaxed);
				worker.state_since_rep_.store(
					end_now.time_since_epoch().count(), std::memory_order_release);
			}
		} burst_guard{*this, burst_start};

		const bool log_debug = context_.is_logging_enabled(common::interfaces::log_level::debug);
		const bool has_monitoring = (context_.monitoring() != nullptr);
		std::optional<common::VoidResult> last_error;

		const job::current_queue_scope burst_queue_scope{local_queue ? &local_queue : nullptr};
		const optional_worker_tls_scope tls_scope{
			ws_active, this, ws_active ? sc->owner_pool.load(std::memory_order_acquire) : nullptr};

		while (!batch_buffer_.empty())
		{
			for (auto& current_job : batch_buffer_)
			{
				execute_job_item(current_job, local_worker_token, log_debug, has_monitoring, last_error);
			}

			batch_buffer_.clear();

			const bool queue_stopped =
				local_queue ? local_queue->is_stopped() : local_adapter->is_stopped();
			if (last_error.has_value() ||
			    queue_stopped ||
			    sc->immediate_stop_requested.load(std::memory_order_acquire) ||
			    queue_replacement_pending_.load(std::memory_order_acquire) ||
			    local_worker_token.is_cancelled())
			{
				break;
			}

			if (ws_active)
			{
				if (pop_local_job())
				{
					continue;
				}
				const std::size_t pulled = local_queue
					? local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count)
					: local_adapter->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count);
				if (pulled > 0)
				{
					spill_surplus_to_local();
					continue;
				}
				if (try_steal_work_batch(batch_buffer_, false))
				{
					continue;
				}
				break;
			}

			if (pop_local_job())
			{
				continue;
			}
			if (local_queue)
			{
				(void)local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count);
			}
			else
			{
				(void)local_adapter->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count);
			}
		}

		if (last_error.has_value())
		{
			return last_error.value();
		}

		return common::ok();
	}

	auto thread_worker::do_work() -> common::VoidResult
	{
		if (auto* sc = stealing_ptr_.load(std::memory_order_acquire); sc != nullptr) [[unlikely]]
		{
			return do_work_with_stealing(sc);
		}

		const auto current_gen = queue_generation_.load(std::memory_order_acquire);
		if ((worker_cached_queue_ == nullptr && worker_cached_adapter_ == nullptr) ||
		    current_gen != worker_cached_generation_ ||
		    worker_cached_token_.is_empty())
		{
			std::lock_guard<std::mutex> lock(queue_mutex_);
			if (job_queue_ == nullptr && queue_adapter_ == nullptr)
			{
				return common::error_info{
					static_cast<int>(error_code::resource_allocation_failed),
					"there is no job_queue",
					"thread_system"
				};
			}
			worker_cached_queue_ = job_queue_;
			worker_cached_adapter_ = queue_adapter_;
			worker_cached_generation_ = queue_generation_.load(std::memory_order_acquire);
			if (worker_cancellation_token_.is_empty() && !is_stop_requested())
			{
				worker_cancellation_token_ = cancellation_token::create();
			}
			worker_cached_token_ = worker_cancellation_token_;
		}
		const std::shared_ptr<job_queue>& local_queue = worker_cached_queue_;
		const std::shared_ptr<pool_queue_adapter_interface>& local_adapter = worker_cached_adapter_;
		const cancellation_token& local_worker_token = worker_cached_token_;

		constexpr std::size_t kBatchSize = 8;
		const std::size_t worker_count = pool_worker_count_.load(std::memory_order_relaxed);
		batch_buffer_.clear();
		if (batch_buffer_.capacity() < kBatchSize)
		{
			batch_buffer_.reserve(kBatchSize);
		}
		struct batch_buffer_guard
		{
			std::vector<std::unique_ptr<job>>& buffer;
			~batch_buffer_guard() { buffer.clear(); }
		} buffer_guard{batch_buffer_};

		auto fetch_initial_work = [&]() -> bool
		{
			if (local_queue == nullptr)
			{
				if (local_adapter->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
				{
					return true;
				}

				is_idle_.store(true, std::memory_order_relaxed);
				auto dequeue_result = local_adapter->dequeue();
				if (dequeue_result.is_ok())
				{
					batch_buffer_.push_back(std::move(dequeue_result.value()));
					return true;
				}

				return false;
			}

			// Try non-blocking zero-alloc adaptive batch drain first
			if (local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
			{
				return true;
			}

			// Phase 1: Bounded spinner per queue prevents CPU oversubscription on
			// multi-worker pools while keeping small (<=2-worker) pools spin-active on spare cores.
			static const std::size_t hw_threads = std::thread::hardware_concurrency();
			const std::size_t max_spinners =
				(worker_count <= 2 && hw_threads > worker_count) ? worker_count : 1;
			if (local_queue->try_acquire_spinner(max_spinners))
			{
				struct spinner_guard
				{
					job_queue& queue;
					bool active{true};
					auto release() noexcept -> void
					{
						if (active)
						{
							active = false;
							queue.release_spinner();
						}
					}
					~spinner_guard() { release(); }
				} guard{*local_queue};

				constexpr int spin_count = 512;
				for (int i = 0; i < spin_count; ++i)
				{
					if (local_queue->is_stopped())
					{
						return false;
					}

					if (local_queue->has_pending_work_relaxed())
					{
						// Release spinner slot before dequeue_batch_into() so Dekker seq_cst
						// ordering guarantees zero lost wakeups.
						guard.release();
						if (local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
						{
							return true;
						}
						if (local_queue->try_acquire_spinner(max_spinners))
						{
							guard.active = true;
							continue;
						}
						break;
					}

					// CPU pause hint to reduce contention and power consumption
					cpu_pause_hint();
				}

				// Dekker re-check after releasing the spinner slot before sleeping on CV
				guard.release();
				if (local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count) > 0)
				{
					return true;
				}
			}

			// Phase 2: Block on job_queue's condition variable
			is_idle_.store(true, std::memory_order_relaxed);
			auto dequeue_result = local_queue->dequeue();
			if (dequeue_result.is_ok())
			{
				batch_buffer_.push_back(std::move(dequeue_result.value()));
				return true;
			}

			return false;
		};

		if (!fetch_initial_work())
		{
			return common::ok();
		}

		// Transition from idle to busy once for the burst
		const auto burst_start = std::chrono::steady_clock::now();
		{
			const auto state_since = get_state_since();
			if (is_idle_.load(std::memory_order_relaxed))
			{
				const auto idle_duration = std::chrono::duration_cast<std::chrono::nanoseconds>(
					burst_start - state_since);
				total_idle_time_ns_.fetch_add(
					static_cast<std::uint64_t>(idle_duration.count()),
					std::memory_order_relaxed);
			}
			is_idle_.store(false, std::memory_order_relaxed);
			state_since_rep_.store(burst_start.time_since_epoch().count(), std::memory_order_release);
			current_job_start_time_ = burst_start;
		}

		// Ensure busy time and idle state transition run on every exit path
		struct burst_state_guard
		{
			thread_worker& worker;
			std::chrono::steady_clock::time_point start;

			~burst_state_guard()
			{
				const auto end_now = std::chrono::steady_clock::now();
				const auto busy_duration = std::chrono::duration_cast<std::chrono::nanoseconds>(
					end_now - start);
				worker.total_busy_time_ns_.fetch_add(
					static_cast<std::uint64_t>(busy_duration.count()),
					std::memory_order_relaxed);
				worker.is_idle_.store(true, std::memory_order_relaxed);
				worker.state_since_rep_.store(
					end_now.time_since_epoch().count(), std::memory_order_release);
			}
		} burst_guard{*this, burst_start};

		const bool log_debug = context_.is_logging_enabled(common::interfaces::log_level::debug);
		const bool has_monitoring = (context_.monitoring() != nullptr);
		std::optional<common::VoidResult> last_error;

		// Attach queue once for the whole burst rather than bumping weak_ptr control blocks per job
		const job::current_queue_scope burst_queue_scope{local_queue ? &local_queue : nullptr};

		while (!batch_buffer_.empty())
		{
			for (auto& current_job : batch_buffer_)
			{
				execute_job_item(current_job, local_worker_token, log_debug, has_monitoring, last_error);
			}

			batch_buffer_.clear();

			const bool queue_stopped =
				local_queue ? local_queue->is_stopped() : local_adapter->is_stopped();
			if (last_error.has_value() ||
			    queue_stopped ||
			    queue_replacement_pending_.load(std::memory_order_acquire) ||
			    local_worker_token.is_cancelled())
			{
				break;
			}

			if (local_queue)
			{
				(void)local_queue->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count);
			}
			else
			{
				(void)local_adapter->dequeue_batch_into(batch_buffer_, kBatchSize, worker_count);
			}
		}

		if (last_error.has_value())
		{
			return last_error.value();
		}

		return common::ok();
	}

	std::size_t thread_worker::get_worker_id() const
	{
		return worker_id_;
	}

	/**
	 * @brief Checks if the worker is currently idle (not processing a job).
	 *
	 * Implementation details:
	 * - Returns current state of is_idle_ flag
	 * - Relaxed memory ordering sufficient (advisory-only value)
	 * - No synchronization needed (snapshot of current state)
	 *
	 * @return true if worker is idle, false if actively processing a job
	 */
	bool thread_worker::is_idle() const noexcept
	{
		return is_idle_.load(std::memory_order_relaxed);
	}

	/**
	 * @brief Propagates cancellation signal to the currently executing job.
	 *
	 * Implementation details:
	 * - Called from thread_base::stop() when worker shutdown is requested
	 * - First cancels the worker's cancellation token (affects all future jobs)
	 * - Then directly cancels the current job's token if a job is running
	 * - Uses mutex synchronization to prevent use-after-free race condition
	 *
	 * Cancellation Propagation:
	 * 1. Cancel worker_cancellation_token_ (prevents new jobs from starting)
	 * 2. Acquire queue_mutex_ to safely access current job
	 * 3. If a job is running, get its cancellation token and cancel it
	 * 4. Job will detect cancellation on its next is_cancelled() check
	 *
	 * Thread Safety (Issue #225 fix):
	 * - Called from stop() thread (not worker thread)
	 * - Uses queue_mutex_ to synchronize with do_work() job destruction
	 * - Prevents data race between job destructor and virtual method call
	 * - This fixes EXC_BAD_ACCESS on ARM64 caused by use-after-free
	 *
	 * Race Condition Fixed:
	 * - Before: on_stop_requested() could access job while do_work() was destroying it
	 * - After: queue_mutex_ ensures job is not destroyed while being accessed
	 * - do_work() now destroys job while holding the mutex
	 *
	 * @note This implements cooperative cancellation - the job must check
	 *       its cancellation token periodically to actually stop execution.
	 */
	auto thread_worker::on_stop_requested() -> void
	{
		cancellation_token worker_token;
		cancellation_token job_token;
		bool has_job_token = false;
		std::string job_name;

		{
			std::lock_guard<std::mutex> lock(queue_mutex_);
			worker_token = worker_cancellation_token_;
		}

		{
			std::lock_guard<std::mutex> inspect_lock(current_job_mutex_);
			auto* job_ptr = current_job_.load(std::memory_order_acquire);
			if (job_ptr != nullptr && job_ptr != kInspectingJobSentinel &&
			    current_job_.compare_exchange_strong(
			        job_ptr, kInspectingJobSentinel,
			        std::memory_order_acq_rel,
			        std::memory_order_acquire))
			{
				job_token = job_ptr->get_cancellation_token();
				has_job_token = true;

				if (context_.is_logging_enabled(common::interfaces::log_level::debug))
				{
					job_name = job_ptr->get_name();
				}

				current_job_.store(job_ptr, std::memory_order_release);
			}
		}

		if (has_job_token && !job_name.empty())
		{
			context_.log(common::interfaces::log_level::debug,
			            formatter::format("Cancellation requested for job: {} on worker {}",
			                            job_name, worker_id_));
		}

		// Invoke cancellation callbacks outside locks
		worker_token.cancel();
		if (has_job_token)
		{
			job_token.cancel();
		}
	}

	std::uint64_t thread_worker::get_jobs_completed() const noexcept
	{
		return jobs_completed_.load(std::memory_order_relaxed);
	}

	std::uint64_t thread_worker::get_jobs_failed() const noexcept
	{
		return jobs_failed_.load(std::memory_order_relaxed);
	}

	std::chrono::nanoseconds thread_worker::get_total_busy_time() const noexcept
	{
		return std::chrono::nanoseconds{total_busy_time_ns_.load(std::memory_order_relaxed)};
	}

	std::chrono::nanoseconds thread_worker::get_total_idle_time() const noexcept
	{
		return std::chrono::nanoseconds{total_idle_time_ns_.load(std::memory_order_relaxed)};
	}

	std::chrono::steady_clock::time_point thread_worker::get_state_since() const noexcept
	{
		auto rep = state_since_rep_.load(std::memory_order_acquire);
		return std::chrono::steady_clock::time_point{
			std::chrono::steady_clock::duration{rep}
		};
	}

	std::optional<diagnostics::job_info> thread_worker::get_current_job_info() const noexcept
	{
		std::lock_guard<std::mutex> inspect_lock(current_job_mutex_);
		auto* job_ptr = current_job_.load(std::memory_order_acquire);
		if (job_ptr == nullptr || job_ptr == kInspectingJobSentinel ||
		    !current_job_.compare_exchange_strong(
		        job_ptr, kInspectingJobSentinel,
		        std::memory_order_acq_rel,
		        std::memory_order_acquire))
		{
			return std::nullopt;
		}

		diagnostics::job_info info;
		info.job_id = job_ptr->get_job_id();
		info.job_name = job_ptr->get_name();
		info.status = diagnostics::job_status::running;
		info.start_time = current_job_start_time_;
		info.enqueue_time = job_ptr->get_enqueue_time();
		info.executed_by = std::this_thread::get_id();

		current_job_.store(job_ptr, std::memory_order_release);

		auto now = std::chrono::steady_clock::now();
		info.execution_time = std::chrono::duration_cast<std::chrono::nanoseconds>(
			now - info.start_time
		);
		info.wait_time = calculate_wait_time(info.start_time, info.enqueue_time);

		return info;
	}
} // namespace kcenon::thread
