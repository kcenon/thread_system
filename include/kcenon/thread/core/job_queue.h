// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file job_queue.h
 * @brief Thread-safe FIFO job queue with optional bounded size.
 *
 * Provides a mutex-based job queue supporting enqueue, blocking/non-blocking
 * dequeue, batch operations, and graceful shutdown. Implements both
 * scheduler_interface and queue_capabilities_interface.
 *
 * @see adaptive_job_queue For the auto-switching mutex/lock-free queue
 * @see lockfree_job_queue For the lock-free Michael-Scott queue
 */

#pragma once

#include "job.h"
#include <kcenon/thread/utils/formatter.h>
#include "callback_job.h"
#include <kcenon/thread/utils/convert_string.h>
#include "error_handling.h"
#include <kcenon/thread/interfaces/scheduler_interface.h>
#include <kcenon/thread/interfaces/queue_capabilities_interface.h>
#include <kcenon/thread/diagnostics/job_info.h>

#include <chrono>
#include <mutex>
#include <deque>
#include <vector>
#include <tuple>
#include <atomic>
#include <optional>
#include <string_view>
#include <type_traits>
#include <condition_variable>
#include <memory>
#include <functional>

namespace kcenon::thread
{
	/**
	 * @class job_queue
	 * @brief A thread-safe job queue for managing and dispatching work items.
	 *
	 * The @c job_queue class provides a synchronized queue for storing and retrieving
	 * @c job objects (or derived classes). Multiple threads can safely enqueue and
	 * dequeue jobs, ensuring proper synchronization and preventing data races.
	 *
	 * This class inherits from @c std::enable_shared_from_this, which allows it to
	 * create @c std::shared_ptr instances referring to itself via @c get_ptr(). This
	 * is often useful when passing a @c job_queue pointer to jobs themselves or other
	 * components that need a safe, shared reference to the queue.
	 *
	 * ### Typical Usage
	 * 1. Create a @c job_queue instance, typically via @c std::make_shared.
	 * 2. Enqueue @c job objects (or derived types) using @c enqueue().
	 * 3. One or more worker threads repeatedly call @c dequeue() to retrieve jobs
	 *    and process them.
	 * 4. Call @c stop() and possibly @c clear() to shut down the queue
	 *    gracefully when all jobs are done or when the system is stopping.
	 */
	class job_queue : public std::enable_shared_from_this<job_queue>,
	                  public scheduler_interface,
	                  public queue_capabilities_interface
	{
	public:
		/**
		 * @brief Constructs a new, empty @c job_queue.
		 *
		 * @param max_size Optional maximum queue size. If set, enqueue will fail when
		 *                 the queue reaches this size. Use std::nullopt for unlimited.
		 *
		 * Initializes internal synchronization primitives and sets all flags to
		 * their default states (e.g., @c notify_ = false, @c stop_ = false).
		 */
		explicit job_queue(std::optional<std::size_t> max_size = std::nullopt);

		/**
		 * @brief Virtual destructor. Cleans up resources used by the @c job_queue.
		 */
		virtual ~job_queue(void);

		/**
		 * @brief Obtains a @c std::shared_ptr that points to this queue instance.
		 * @return A shared pointer to the current @c job_queue object.
		 *
		 * Because @c job_queue inherits from @c std::enable_shared_from_this, calling
		 * @c get_ptr() allows retrieving a @c shared_ptr<job_queue> from within
		 * member functions of @c job_queue.
		 */
		[[nodiscard]] auto get_ptr(void) -> std::shared_ptr<job_queue>;

		/**
		 * @brief Checks if the queue is in a "stopped" state.
		 * @return @c true if the queue is stopped, @c false otherwise.
		 *
		 * When stopped, worker threads are typically notified to cease waiting for
		 * new jobs. New jobs may still be enqueued, but it is up to the system design
		 * how they are handled in a stopped state.
		 */
		[[nodiscard]] auto is_stopped() const -> bool;

		/**
		 * @brief Sets the 'notify' flag for this queue.
		 * @param notify If @c true, signals that enqueue should notify waiting threads.
		 *               If @c false, jobs can still be enqueued, but waiting threads
		 *               won't be automatically notified.
		 */
		auto set_notify(bool notify) -> void;

		/**
		 * @brief scheduler_interface implementation: schedule a job
		 */
		auto schedule(std::unique_ptr<job>&& value) -> common::VoidResult override { return enqueue(std::move(value)); }

		/**
		 * @brief scheduler_interface implementation: get next job
		 */
		auto get_next_job() -> common::Result<std::unique_ptr<job>> override { return dequeue(); }

		/**
		 * @brief Enqueues a new job into the queue.
		 * @param value A unique pointer to the job being added.
		 * @return A common::VoidResult indicating success or an error message.
		 *
		 * This method is thread-safe. If @c notify_ is set to @c true, a waiting
		 * thread (if any) will be notified upon successful enqueue.
		 */
		[[nodiscard]] virtual auto enqueue(std::unique_ptr<job>&& value) -> common::VoidResult;

		/**
		 * @brief Type-safe enqueue for job subclasses.
		 *
		 * This template method provides type-safe job submission, allowing callers
		 * to enqueue jobs without explicit casting. The JobType must be derived
		 * from the base job class.
		 *
		 * @tparam JobType A type derived from job
		 * @param value A unique pointer to the job being added.
		 * @return A common::VoidResult indicating success or an error message.
		 *
		 * @code
		 * // Instead of typed_job_queue, use job_queue with template enqueue:
		 * auto queue = std::make_shared<job_queue>();
		 * queue->enqueue<my_custom_job>(std::make_unique<my_custom_job>());
		 * @endcode
		 */
		template<typename JobType, typename = std::enable_if_t<std::is_base_of_v<job, JobType>>>
		[[nodiscard]] auto enqueue(std::unique_ptr<JobType>&& value) -> common::VoidResult
		{
			return enqueue(std::unique_ptr<job>(std::move(value)));
		}

		/**
		 * @brief Enqueues a batch of jobs into the queue.
		 * @param jobs A vector of unique pointers to the jobs being added.
		 * @return A common::VoidResult indicating success or an error message.
		 */
		[[nodiscard]] virtual auto enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs) -> common::VoidResult;

		/**
		 * @brief Dequeues a job from the queue in FIFO order (blocking operation).
		 * @return A common::Result<std::unique_ptr<job>> containing either a valid job
		 *         or an error object.
		 *
		 * If the queue is empty, the caller will block until a job becomes available
		 * or the queue is stopped. Use try_dequeue() for non-blocking operation.
		 */
		[[nodiscard]] virtual auto dequeue(void) -> common::Result<std::unique_ptr<job>>;

		/**
		 * @brief Dequeues a job from the queue, waiting up to @p timeout if empty.
		 * @param timeout Maximum duration to wait on the queue's condition variable.
		 * @return A dequeued job, or an error when stopped or when @p timeout expires.
		 *
		 * Uses the same waiter and pending-wakeup accounting as @c dequeue() so
		 * notifications wake blocked workers immediately instead of polling-sleeping.
		 */
		[[nodiscard]] auto dequeue_wait_for(std::chrono::nanoseconds timeout)
			-> common::Result<std::unique_ptr<job>>;

		/**
		 * @brief Wakes one waiter blocked inside @c dequeue_wait_for() without enqueueing.
		 *
		 * Used by work-stealing local deque pushes so idle peers wake promptly to
		 * inspect local deques when work bypasses the central queue.
		 */
		auto notify_waiter() noexcept -> void;

		/**
		 * @brief Attempts to dequeue a job from the queue without blocking.
		 * @return A common::Result<std::unique_ptr<job>> containing either a valid job
		 *         or an error object.
		 *
		 * If the queue is empty, this method returns immediately with an error
		 * instead of blocking. This is useful for polling-based consumers.
		 */
		[[nodiscard]] virtual auto try_dequeue(void) -> common::Result<std::unique_ptr<job>>;

		/**
		 * @brief Dequeues all remaining jobs from the queue without processing them.
		 * @return A @c std::deque of unique_ptr<job> containing all jobs that were
		 *         in the queue at the time of the call.
		 *
		 * Similar to @c clear(), but returns the dequeued jobs to the caller for
		 * potential inspection or manual processing.
		 */
		[[nodiscard]] virtual auto dequeue_batch(void) -> std::deque<std::unique_ptr<job>>;

		/**
		 * @brief Dequeues up to N jobs in a single operation (micro-batching).
		 * @param max_count Maximum number of jobs to dequeue (typically 4-8)
		 * @return A @c std::deque of unique_ptr<job> containing dequeued jobs
		 *
		 * This method implements micro-batching to reduce mutex contention:
		 * - Acquires lock once for multiple jobs (vs N separate dequeues)
		 * - Reduces overhead under high contention scenarios
		 * - Provides better cache locality for job processing
		 * - Returns fewer jobs if queue has less than max_count
		 *
		 * Recommended batch sizes:
		 * - Light load: 4 jobs (balance latency and throughput)
		 * - Heavy contention: 8 jobs (amortize lock overhead)
		 *
		 * Use Cases:
		 * - High-throughput scenarios with many producers/consumers
		 * - Reducing lock contention in multi-threaded workloads
		 * - Improving cache efficiency for batch processing
		 */
		[[nodiscard]] virtual auto dequeue_batch_limited(std::size_t max_count)
			-> std::deque<std::unique_ptr<job>>;

		/**
		 * @brief Dequeues up to N jobs into a caller-supplied vector buffer without
		 *        allocating when empty or when the buffer already has capacity.
		 * @param out Destination vector (caller manages capacity; cleared before appending or appended to)
		 * @param max_count Maximum number of jobs to extract
		 * @param worker_count Active worker count used to scale batch size and avoid hoarding
		 * @return Number of jobs extracted into @p out
		 */
		auto dequeue_batch_into(std::vector<std::unique_ptr<job>>& out,
		                        std::size_t max_count,
		                        std::size_t worker_count = 1) -> std::size_t;

		/**
		 * @brief Fast relaxed check for whether pending jobs exist in the queue.
		 * @return @c true if @c atomic_size_ is non-zero (best-effort spin hint).
		 */
		[[nodiscard]] auto has_pending_work_relaxed() const noexcept -> bool
		{
			return atomic_size_.load(std::memory_order_relaxed) != 0;
		}

		/**
		 * @brief Attempts to claim a bounded active-spinner slot for this queue.
		 * @param max_spinners Maximum concurrent spinners allowed for this queue.
		 * @return @c true if a spinner slot was claimed, @c false otherwise.
		 */
		[[nodiscard]] auto try_acquire_spinner(std::size_t max_spinners = 1) noexcept -> bool;

		/**
		 * @brief Releases a previously claimed active-spinner slot.
		 */
		auto release_spinner() noexcept -> void;

		/**
		 * @brief Removes all jobs currently in the queue without processing them.
		 *
		 * This operation is thread-safe and can be used to discard pending jobs,
		 * typically during shutdown or error recovery. It does not affect the
		 * @c stop_ or @c notify_ flags.
		 */
		virtual auto clear(void) -> void;

		/**
		 * @brief Checks if the queue is currently empty.
		 * @return @c true if the queue has no pending jobs, @c false otherwise.
		 * 
		 * @note This method is thread-safe.
		 */
		[[nodiscard]] auto empty(void) const -> bool;

		/**
		 * @brief Returns the current number of jobs in the queue.
		 * @return The number of pending jobs.
		 *
		 * @note This method is thread-safe.
		 */
		[[nodiscard]] auto size(void) const -> std::size_t;

		/**
		 * @brief Get memory footprint statistics for the queue.
		 *
		 * Provides estimated memory usage for debugging and monitoring.
		 * Useful for detecting memory leaks or excessive queue growth.
		 *
		 * @return Structure containing memory usage estimates
		 */
		struct memory_stats {
			std::size_t queue_size_bytes;      // Estimated queue memory usage
			std::size_t pending_job_count;     // Number of jobs in queue
			std::size_t node_overhead_bytes;   // Deque node overhead estimate
		};

		[[nodiscard]] auto get_memory_stats() const -> memory_stats;

		/**
		 * @brief Signals the queue to stop waiting for new jobs (e.g., during shutdown).
		 *
		 * Sets the @c stop_ flag to @c true and notifies any threads that might be
		 * blocked in @c dequeue(). This allows worker threads to exit gracefully
		 * rather than remain blocked indefinitely.
		 *
		 * This method provides a consistent API with thread_pool and thread_base classes.
		 */
		auto stop(void) -> void;

		/**
		 * @brief Returns a string representation of this job_queue.
		 * @return A std::string describing the state of the queue (e.g., size, flags).
		 *
		 * Primarily used for logging and debugging. Derived classes may override
		 * this to include additional diagnostic information.
		 */
		[[nodiscard]] virtual auto to_string(void) const -> std::string;

		/**
		 * @brief Returns capabilities of this job_queue implementation.
		 * @return Queue capabilities struct describing this implementation.
		 *
		 * job_queue provides:
		 * - Exact size: size() returns precise count (mutex-protected)
		 * - Atomic empty check: empty() is consistent (mutex-protected)
		 * - Not lock-free: Uses mutex for synchronization
		 * - Batch operations: Supports enqueue_batch/dequeue_batch
		 * - Blocking wait: Supports blocking dequeue()
		 * - Stop support: Supports stop() for graceful shutdown
		 */
		[[nodiscard]] auto get_capabilities() const -> queue_capabilities override {
			return queue_capabilities{
				.exact_size = true,
				.atomic_empty_check = true,
				.lock_free = false,
				.wait_free = false,
				.supports_batch = true,
				.supports_blocking_wait = true,
				.supports_stop = true
			};
		}

		// ============================================
		// Bounded queue functionality (merged from bounded_job_queue)
		// ============================================

		/**
		 * @brief Check if queue has a size limit
		 * @return true if max_size is set, false otherwise
		 */
		[[nodiscard]] auto is_bounded() const -> bool;

		/**
		 * @brief Get the maximum queue size
		 * @return The maximum size, or std::nullopt if unlimited
		 */
		[[nodiscard]] auto get_max_size() const -> std::optional<std::size_t>;

		/**
		 * @brief Set maximum queue size
		 * @param max_size New maximum size (std::nullopt for unlimited)
		 */
		auto set_max_size(std::optional<std::size_t> max_size) -> void;

		/**
		 * @brief Check if queue is at capacity
		 * @return true if queue is at max_size, false otherwise
		 */
		[[nodiscard]] auto is_full() const -> bool;

		// ============================================
		// Diagnostics support
		// ============================================

		/**
		 * @brief Inspects pending jobs in the queue without removing them.
		 * @param limit Maximum number of jobs to inspect (0 = all).
		 * @return Vector of job_info for pending jobs.
		 *
		 * Thread Safety:
		 * - Acquires mutex for safe inspection
		 * - Returns snapshot of current queue state
		 * - No performance impact on normal queue operations
		 *
		 * Use Cases:
		 * - Diagnostics and monitoring
		 * - Queue depth analysis
		 * - Job wait time tracking
		 */
		[[nodiscard]] virtual auto inspect_pending_jobs(std::size_t limit = 100) const
			-> std::vector<diagnostics::job_info>;

	protected:
		/**
		 * @brief Enqueues a job without checking the size limit.
		 *
		 * For subclasses whose policy accepts a job into a full queue, such as
		 * backpressure_job_queue with backpressure_decision::accept.
		 * @param value Unique pointer to job (moved into queue)
		 * @return Empty result on success, error if stopped or the job is null
		 */
		auto enqueue_ignoring_limit(std::unique_ptr<job>&& value) -> common::VoidResult;

		/**
		 * @brief Checks if waiting consumers should be notified while holding @c mutex_.
		 * @param qsize Current queue size after mutation.
		 * @return @c true if caller should invoke @c condition_.notify_one() after unlocking.
		 */
		auto check_notify_locked(std::size_t qsize) noexcept -> bool;

		/**
		 * @brief If @c true, threads waiting for new jobs are notified when a new job
		 *        is enqueued. If @c false, enqueuing does not automatically trigger
		 *        a notification.
		 */
		std::atomic_bool notify_;

		/**
		 * @brief Indicates whether the queue has been signaled to stop.
		 *
		 * Setting @c stop_ to @c true typically causes waiting threads to
		 * unblock and exit their waiting loop.
		 */
		std::atomic_bool stop_;

		/**
		 * @brief Mutex to protect access to the underlying @c queue_ container and related state.
		 *
		 * Any operation that modifies or reads the queue should lock this mutex to
		 * ensure thread safety.
		 */
		mutable std::mutex mutex_;

		/**
		 * @brief Condition variable used to signal worker threads.
		 *
		 * Used in combination with @c mutex_ to block or notify threads waiting
		 * for new jobs.
		 */
		std::condition_variable condition_;

	private:
		/**
		 * @brief The underlying container storing the jobs in FIFO order.
		 *
		 * @note This container is guarded by @c mutex_ and should only be modified
		 *       while holding the lock. The size of this container should be the only
		 *       source of truth for the queue size to prevent inconsistencies.
		 */
		std::deque<std::unique_ptr<job>> queue_;

		/**
		 * @brief Optional maximum queue size.
		 *
		 * If set, enqueue operations will fail when the queue reaches this size.
		 * std::nullopt means unlimited size (default behavior).
		 */
		std::optional<std::size_t> max_size_;

		/**
		 * @brief Atomic size counter for lock-free read-only queries.
		 *
		 * Maintained in sync with queue_ by enqueue/dequeue operations.
		 * Allows empty(), size(), and is_full() to operate without mutex.
		 */
		alignas(64) std::atomic<std::size_t> atomic_size_{0};

		/**
		 * @brief Number of consumer threads currently blocked in dequeue().
		 *
		 * Guarded by @c mutex_. Used to avoid condition_variable notifications
		 * when no consumers are waiting.
		 */
		std::size_t waiters_{0};

		/**
		 * @brief In-flight condition_variable notify_one() tokens not yet consumed.
		 *
		 * Guarded by @c mutex_. Limits concurrent wakeups to one active wakeup
		 * chain when queued work remains, avoiding thundering-herd wakeups.
		 */
		std::size_t pending_wakeups_{0};

		/**
		 * @brief External wake tokens issued by @c notify_waiter() for work-stealing.
		 *
		 * Guarded by @c mutex_. Consumed by @c dequeue_wait_for() so an idle worker
		 * wakes immediately to attempt stealing even though the central queue is empty.
		 */
		std::size_t external_wakeups_{0};

		/**
		 * @brief Count of worker threads currently spinning on this queue before blocking.
		 *
		 * Used with Dekker seq_cst ordering against @c atomic_size_ so producers can
		 * skip redundant futex wakeups while keeping zero-lost-wakeup guarantees.
		 */
		alignas(64) std::atomic<std::size_t> active_spinners_{0};

		/**
		 * @brief Number of threads currently inside timed @c dequeue_wait_for() waits.
		 *
		 * Checked lock-free by @c notify_waiter() before acquiring @c mutex_.
		 * Packed into trailing padding after @c active_spinners_ to keep @c sizeof(job_queue) unchanged.
		 */
		std::atomic<std::size_t> timed_waiters_{0};
	};
}

// ----------------------------------------------------------------------------
// Formatter specializations for job_queue
// ----------------------------------------------------------------------------

#include <kcenon/thread/utils/formatter_macros.h>

// Generate formatter specializations for kcenon::thread::job_queue
DECLARE_FORMATTER(kcenon::thread::job_queue)
