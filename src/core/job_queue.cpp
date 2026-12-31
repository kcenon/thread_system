// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/job_queue.h>

#include <algorithm>

/**
 * @file job_queue.cpp
 * @brief Implementation of thread-safe FIFO job queue for thread system.
 *
 * This file contains the implementation of the job_queue class, which provides
 * a thread-safe container for storing and retrieving job objects in FIFO order.
 * The queue supports both single and batch operations with blocking/non-blocking variants.
 */

namespace kcenon::thread
{
	/**
	 * @brief Constructs a new job_queue with optional size limit.
	 *
	 * Implementation details:
	 * - notify_ starts as true (enables condition variable notifications)
	 * - stop_ starts as false (queue is active)
	 * - mutex_ and condition_ are default constructed
	 * - queue_ is an empty deque ready for job storage
	 * - max_size_ controls the maximum queue size (std::nullopt = unlimited)
	 *
	 * The queue is immediately ready for use after construction.
	 *
	 * @param max_size Optional maximum queue size. If set, enqueue will fail
	 *                 when the queue reaches this size. Use std::nullopt for unlimited.
	 */
	job_queue::job_queue(std::optional<std::size_t> max_size)
		: notify_(true), stop_(false), mutex_(), condition_(), queue_(), max_size_(max_size) {}

	/**
	 * @brief Destroys the job_queue.
	 * 
	 * Implementation details:
	 * - Any remaining jobs in the queue are automatically destroyed
	 * - No explicit cleanup needed due to RAII design
	 * - Any threads waiting on dequeue() will be unblocked by the stop mechanism
	 */
	job_queue::~job_queue(void) {}

	/**
	 * @brief Returns a shared pointer to this job_queue instance.
	 * 
	 * Implementation details:
	 * - Uses std::enable_shared_from_this to safely create shared_ptr
	 * - Required for passing the queue to multiple threads safely
	 * - Ensures proper lifetime management of the queue object
	 * 
	 * @return Shared pointer to this job_queue
	 */
	auto job_queue::get_ptr(void) -> std::shared_ptr<job_queue> { return shared_from_this(); }

	/**
	 * @brief Checks if the queue has been stopped.
	 * 
	 * Implementation details:
	 * - Uses atomic load for thread-safe access
	 * - When stopped, dequeue operations will fail instead of blocking
	 * - Used to coordinate shutdown between producer and consumer threads
	 * 
	 * @return true if queue is stopped, false if active
	 */
	auto job_queue::is_stopped() const -> bool { return stop_.load(); }

	/**
	 * @brief Controls whether enqueue operations notify waiting threads.
	 * 
	 * Implementation details:
	 * - Uses atomic store for thread-safe modification
	 * - When false, enqueue won't wake up threads waiting in dequeue()
	 * - Useful for batch operations to avoid excessive notifications
	 * - Default is true (notifications enabled)
	 * 
	 * @param notify true to enable notifications, false to disable
	 */
	auto job_queue::set_notify(bool notify) -> void { notify_.store(notify); }

	auto job_queue::try_acquire_spinner(std::size_t max_spinners) noexcept -> bool
	{
		if (max_spinners == 0)
		{
			return false;
		}

		std::size_t current = active_spinners_.load(std::memory_order_relaxed);
		while (current < max_spinners)
		{
			if (active_spinners_.compare_exchange_weak(
			        current, current + 1,
			        std::memory_order_acq_rel,
			        std::memory_order_relaxed))
			{
				return true;
			}
		}
		return false;
	}

	auto job_queue::release_spinner() noexcept -> void
	{
		active_spinners_.fetch_sub(1, std::memory_order_seq_cst);
	}

	auto job_queue::check_notify_locked(std::size_t qsize) noexcept -> bool
	{
		if (qsize > 0 && notify_.load(std::memory_order_relaxed) && waiters_ > 0 && pending_wakeups_ == 0)
		{
			atomic_size_.store(qsize, std::memory_order_seq_cst);
			if (active_spinners_.load(std::memory_order_seq_cst) == 0)
			{
				++pending_wakeups_;
				return true;
			}
			return false;
		}
		atomic_size_.store(qsize, std::memory_order_release);
		return false;
	}

	/**
	 * @brief Adds a single job to the back of the queue.
	 * 
	 * Implementation details:
	 * - First checks if queue is stopped to fail fast
	 * - Validates that the job pointer is not null
	 * - Uses scoped_lock for automatic mutex management
	 * - Moves the job into the queue (zero-copy transfer)
	 * - Optionally notifies one waiting thread if notifications enabled
	 * 
	 * Thread Safety:
	 * - Uses mutex to protect queue modification
	 * - Safe to call concurrently from multiple threads
	 * - notify_one() wakes exactly one waiting thread (fair scheduling)
	 * 
	 * Error Conditions:
	 * - Returns error if queue is stopped
	 * - Returns error if job is null
	 * 
	 * @param value Unique pointer to job (moved into queue)
	 * @return Empty result on success, error on failure
	 */
	auto job_queue::enqueue(std::unique_ptr<job>&& value) -> common::VoidResult
	{
		// Early validation: check if queue is still accepting jobs
		if (stop_.load())
		{
			return common::error_info{static_cast<int>(error_code::queue_stopped), "Job queue is stopped", "thread_system"};
		}

		// Validate input: null jobs are not allowed
		if (value == nullptr)
		{
			return common::error_info{static_cast<int>(error_code::invalid_argument), "cannot enqueue null job", "thread_system"};
		}

		bool should_notify = false;
		{
			// Critical section: modify queue with proper synchronization
			std::scoped_lock<std::mutex> lock(mutex_);

			// Check size limit if bounded
			if (max_size_.has_value() && queue_.size() >= max_size_.value())
			{
				return common::error_info{static_cast<int>(error_code::queue_full), "Job queue is full", "thread_system"};
			}

			// Move job into queue (efficient transfer of ownership)
			queue_.push_back(std::move(value));
			should_notify = check_notify_locked(queue_.size());
		}

		// Conditionally wake at most one waiter outside the lock
		if (should_notify)
		{
			condition_.notify_one();
		}

		return common::ok();
	}

	/**
	 * @brief Adds a job to the queue without checking the size limit.
	 *
	 * Same as enqueue() except that a bounded queue accepts the job even when
	 * it is full. Used by subclasses whose policy explicitly accepts a job into
	 * a full queue (backpressure_decision::accept).
	 *
	 * @param value Unique pointer to job (moved into queue)
	 * @return Empty result on success, error if stopped or the job is null
	 */
	auto job_queue::enqueue_ignoring_limit(std::unique_ptr<job>&& value) -> common::VoidResult
	{
		if (stop_.load())
		{
			return common::error_info{static_cast<int>(error_code::queue_stopped), "Job queue is stopped", "thread_system"};
		}
		if (value == nullptr)
		{
			return common::error_info{static_cast<int>(error_code::invalid_argument), "cannot enqueue null job", "thread_system"};
		}

		bool should_notify = false;
		{
			std::scoped_lock<std::mutex> lock(mutex_);
			queue_.push_back(std::move(value));
			should_notify = check_notify_locked(queue_.size());
		}
		if (should_notify)
		{
			condition_.notify_one();
		}
		return common::ok();
	}

	/**
	 * @brief Adds multiple jobs to the queue in a single operation.
	 * 
	 * Implementation details:
	 * - Validates queue state and input before any modifications
	 * - Pre-validates all jobs to ensure atomicity (all or nothing)
	 * - Uses single lock acquisition for entire batch (better performance)
	 * - Moves all jobs efficiently without copying
	 * - Only notifies once after all jobs are added (avoids notification spam)
	 * 
	 * Performance Benefits:
	 * - Single mutex acquisition vs multiple for individual enqueues
	 * - Single notification vs notification per job
	 * - Reduced contention for high-throughput scenarios
	 * 
	 * Atomicity:
	 * - Either all jobs are added or none are (on validation failure)
	 * - No partial batches in case of null job detection
	 * 
	 * @param jobs Vector of unique pointers to jobs (moved into queue)
	 * @return Empty result on success, error on failure
	 */
	auto job_queue::enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs) -> common::VoidResult
	{
		// Early validation: check if queue is still accepting jobs
		if (stop_.load())
		{
			return common::error_info{static_cast<int>(error_code::queue_stopped), "Job queue is stopped", "thread_system"};
		}

		// Validate batch: empty batches are not allowed
		if (jobs.empty())
		{
			return common::error_info{static_cast<int>(error_code::invalid_argument), "cannot enqueue empty batch", "thread_system"};
		}

		// Pre-validate all jobs before modifying queue (ensures atomicity)
		for (auto& job : jobs)
		{
			if (job == nullptr)
			{
				return common::error_info{static_cast<int>(error_code::invalid_argument), "cannot enqueue null job in batch", "thread_system"};
			}
		}

		bool should_notify = false;
		const std::size_t batch_size = jobs.size();
		{
			// Critical section: add entire batch with single lock acquisition
			std::scoped_lock<std::mutex> lock(mutex_);

			// Check size limit if bounded
			if (max_size_.has_value())
			{
				std::size_t available_space = max_size_.value() - queue_.size();
				if (batch_size > available_space)
				{
					return common::error_info{static_cast<int>(error_code::queue_full),
						"Job queue cannot fit entire batch", "thread_system"};
				}
			}

			// Move all jobs into queue efficiently
			for (auto& job : jobs)
			{
				queue_.push_back(std::move(job));
			}
			should_notify = check_notify_locked(queue_.size());
		}

		// Wake at most one waiting worker outside lock; chained dequeue wakes peers if needed
		if (should_notify)
		{
			condition_.notify_one();
		}

		return common::ok();
	}

	/**
	 * @brief Removes and returns the first job from the queue (blocking operation).
	 *
	 * Implementation details:
	 * - Uses unique_lock (required by condition_variable)
	 * - Blocks until a job is available OR queue is stopped
	 * - Returns error if queue is empty after waking up (indicates stop condition)
	 * - Efficiently moves job out of queue (zero-copy transfer)
	 * - Automatically unlocks mutex when function exits
	 *
	 * Blocking Behavior:
	 * - Waits indefinitely until job available or stop requested
	 * - Uses condition variable for efficient waiting (no busy polling)
	 * - Multiple threads can wait concurrently (fair wake-up via notify_one)
	 *
	 * Stop Coordination:
	 * - Wakes up when stop_.load() becomes true
	 * - Returns error instead of blocking indefinitely during shutdown
	 *
	 * Thread Safety:
	 * - Safe for concurrent access with other dequeue/enqueue operations
	 * - Uses proper synchronization primitives
	 * - Handles race with clear() by re-checking queue state
	 *
	 * Race Condition Fix:
	 * - Prevents TOCTOU bug between condition.wait() and queue access
	 * - Even if wait() returns with !queue_.empty(), another thread could
	 *   call clear() before we access queue_.front()
	 * - Solution: Re-check queue_.empty() while still holding the lock
	 *
	 * @return Unique pointer to job on success, error if queue empty/stopped
	 */
	auto job_queue::dequeue() -> common::Result<std::unique_ptr<job>>
	{
		// Use unique_lock for condition variable operations
		std::unique_ptr<job> value;
		bool should_chain_notify = false;
		{
			std::unique_lock<std::mutex> lock(mutex_);

			// Block until job available OR queue stopped
			if (queue_.empty() && !stop_.load())
			{
				struct waiter_guard
				{
					std::size_t& count;
					~waiter_guard() { --count; }
				};
				++waiters_;
				waiter_guard guard{waiters_};
				while (queue_.empty() && !stop_.load())
				{
					condition_.wait(lock);
					if (pending_wakeups_ > 0)
					{
						--pending_wakeups_;
					}
				}
			}

			// CRITICAL: Re-check queue state while still holding lock
			// This prevents race with clear() that could empty the queue
			// between wait() return and queue access (TOCTOU bug)
			if (queue_.empty())
			{
				return common::error_info{static_cast<int>(error_code::queue_empty), "there are no jobs to dequeue", "thread_system"};
			}

			// Efficiently extract first job from queue
			// At this point, we're guaranteed queue is not empty because:
			// 1. We hold the mutex continuously from wait() return
			// 2. We just verified !queue_.empty() above
			value = std::move(queue_.front());
			queue_.pop_front();
			should_chain_notify = check_notify_locked(queue_.size());
		}

		if (should_chain_notify)
		{
			condition_.notify_one();
		}

		return value;  // Return moved job (caller takes ownership)
	}

	auto job_queue::notify_waiter() noexcept -> void
	{
		if (timed_waiters_.load(std::memory_order_acquire) == 0)
		{
			return;
		}

		bool should_notify = false;
		{
			std::scoped_lock<std::mutex> lock(mutex_);
			if (waiters_ > 0 && external_wakeups_ < waiters_ && !stop_.load(std::memory_order_relaxed))
			{
				++external_wakeups_;
				should_notify = true;
			}
		}

		if (should_notify)
		{
			condition_.notify_one();
		}
	}

	auto job_queue::dequeue_wait_for(std::chrono::nanoseconds timeout)
		-> common::Result<std::unique_ptr<job>>
	{
		std::unique_ptr<job> value;
		bool should_chain_notify = false;
		{
			std::unique_lock<std::mutex> lock(mutex_);

			if (queue_.empty() && !stop_.load() && timeout > std::chrono::nanoseconds::zero())
			{
				const auto deadline = std::chrono::steady_clock::now() + timeout;
				struct waiter_guard
				{
					std::size_t& waiters;
					std::size_t& pending;
					std::size_t& external;
					std::atomic<std::size_t>& timed_waiters;
					~waiter_guard()
					{
						timed_waiters.fetch_sub(1, std::memory_order_relaxed);
						--waiters;
						if (pending > waiters)
						{
							pending = waiters;
						}
						if (external > waiters)
						{
							external = waiters;
						}
					}
				};
				timed_waiters_.fetch_add(1, std::memory_order_seq_cst);
				++waiters_;
				waiter_guard guard{waiters_, pending_wakeups_, external_wakeups_, timed_waiters_};
				while (queue_.empty() && !stop_.load())
				{
					if (external_wakeups_ > 0)
					{
						--external_wakeups_;
						break;
					}
					if (condition_.wait_until(lock, deadline) == std::cv_status::timeout)
					{
						if (!queue_.empty() && pending_wakeups_ > 0)
						{
							--pending_wakeups_;
						}
						if (external_wakeups_ > 0)
						{
							--external_wakeups_;
						}
						break;
					}
					if (pending_wakeups_ > 0)
					{
						--pending_wakeups_;
					}
					if (external_wakeups_ > 0)
					{
						--external_wakeups_;
						break;
					}
				}
			}

			if (queue_.empty())
			{
				return common::error_info{
					static_cast<int>(error_code::queue_empty),
					"there are no jobs to dequeue",
					"thread_system"
				};
			}

			value = std::move(queue_.front());
			queue_.pop_front();
			should_chain_notify = check_notify_locked(queue_.size());
		}

		if (should_chain_notify)
		{
			condition_.notify_one();
		}

		return value;
	}

	/**
	 * @brief Attempts to dequeue a job without blocking (non-blocking operation).
	 *
	 * Implementation details:
	 * - Never blocks, returns immediately regardless of queue state
	 * - Returns error if queue is empty (vs blocking in dequeue())
	 * - Uses scoped_lock for quick queue access and release
	 * - Ideal for polling-based consumers or timeout-based operations
	 *
	 * Performance Benefits:
	 * - No condition variable overhead
	 * - No thread blocking/unblocking costs
	 * - Suitable for high-frequency polling scenarios
	 *
	 * Use Cases:
	 * - Non-blocking consumer threads
	 * - Timeout-based dequeue operations
	 * - Testing scenarios where blocking is undesirable
	 *
	 * @return Unique pointer to job on success, error if queue empty/stopped
	 */
	auto job_queue::try_dequeue() -> common::Result<std::unique_ptr<job>>
	{
		// Early validation: check if queue is stopped or lock-free empty
		if (stop_.load(std::memory_order_acquire))
		{
			return common::error_info{static_cast<int>(error_code::queue_stopped), "Job queue is stopped", "thread_system"};
		}

		if (atomic_size_.load(std::memory_order_acquire) == 0)
		{
			return common::error_info{static_cast<int>(error_code::queue_empty), "there are no jobs to dequeue", "thread_system"};
		}

		// Critical section: check and potentially extract job
		std::scoped_lock<std::mutex> lock(mutex_);

		// Non-blocking check: return error if empty
		if (queue_.empty())
		{
			return common::error_info{static_cast<int>(error_code::queue_empty), "there are no jobs to dequeue", "thread_system"};
		}

		// Efficiently extract first job from queue
		auto value = std::move(queue_.front());
		queue_.pop_front();
		atomic_size_.store(queue_.size(), std::memory_order_release);

		return value;  // Return moved job (caller takes ownership)
	}

	/**
	 * @brief Removes and returns ALL jobs from the queue (non-blocking operation).
	 *
	 * Implementation details:
	 * - Non-blocking: returns immediately regardless of queue state
	 * - Uses efficient swap operation to transfer entire queue contents
	 * - Notifies all waiting threads since queue is now empty
	 * - Returns empty deque if queue was already empty
	 * - Leaves queue in empty state after operation
	 *
	 * Performance Characteristics:
	 * - O(1) complexity due to swap operation (very efficient)
	 * - No copying of job objects (moves ownership)
	 * - Single lock acquisition for entire batch
	 *
	 * Use Cases:
	 * - Shutdown scenarios (drain all pending work)
	 * - Batch processing of accumulated jobs
	 * - Queue migration between workers
	 *
	 * Thread Safety:
	 * - Uses scoped_lock for automatic cleanup
	 * - notify_all() ensures no threads remain blocked on empty queue
	 *
	 * @return Deque containing all jobs that were in the queue
	 */
	auto job_queue::dequeue_batch(void) -> std::deque<std::unique_ptr<job>>
	{
		std::deque<std::unique_ptr<job>> all_items;
		{
			// Critical section: atomically transfer all queue contents
			std::scoped_lock<std::mutex> lock(mutex_);

			// Efficient O(1) transfer of all jobs
			std::swap(queue_, all_items);
			atomic_size_.store(0, std::memory_order_release);

			// Wake all waiting threads since queue is now empty
			condition_.notify_all();
		}

		return all_items;  // Return all extracted jobs
	}

	/**
	 * @brief Dequeues up to N jobs in a single lock acquisition (micro-batching).
	 *
	 * Implementation details:
	 * - Acquires lock once and extracts up to max_count jobs
	 * - Reduces lock contention compared to N individual dequeue() calls
	 * - Returns immediately with available jobs (non-blocking)
	 * - Returns empty deque if queue is empty
	 * - Does not notify condition variable (jobs remain available)
	 *
	 * Performance Characteristics:
	 * - O(N) where N = min(max_count, queue.size())
	 * - Amortizes lock overhead across multiple jobs
	 * - Improves cache locality for batch processing
	 * - Reduces context switching under high contention
	 *
	 * Micro-Batching Benefits:
	 * - With 8-job batches and 100 producers:
	 *   * Reduces lock acquisitions by ~8x
	 *   * Improves throughput by 15-40% under contention
	 * - Minimizes cache line bouncing between threads
	 * - Better CPU pipeline utilization
	 *
	 * Thread Safety:
	 * - Uses scoped_lock for exception safety
	 * - Safe to call concurrently with enqueue/dequeue operations
	 * - No spurious wake-ups since jobs still remain
	 *
	 * @param max_count Maximum number of jobs to extract (typically 4-8)
	 * @return Deque containing up to max_count jobs
	 */
	auto job_queue::dequeue_batch_limited(std::size_t max_count)
		-> std::deque<std::unique_ptr<job>>
	{
		std::deque<std::unique_ptr<job>> batch_items;
		if (max_count == 0)
		{
			return batch_items;
		}
		{
			// Critical section: atomically extract up to max_count jobs
			std::scoped_lock<std::mutex> lock(mutex_);

			// Extract jobs up to max_count or queue size, whichever is smaller
			std::size_t count = std::min(max_count, queue_.size());
			for (std::size_t i = 0; i < count; ++i)
			{
				batch_items.push_back(std::move(queue_.front()));
				queue_.pop_front();
			}
			if (count > 0)
			{
				atomic_size_.store(queue_.size(), std::memory_order_release);
			}
		}

		return batch_items;  // Return extracted batch
	}

	auto job_queue::dequeue_batch_into(std::vector<std::unique_ptr<job>>& out,
	                                     std::size_t max_count,
	                                     std::size_t worker_count) -> std::size_t
	{
		if (max_count == 0 ||
		    stop_.load(std::memory_order_acquire) ||
		    atomic_size_.load(std::memory_order_seq_cst) == 0)
		{
			return 0;
		}

		std::size_t count = 0;
		bool should_chain_notify = false;
		{
			std::scoped_lock<std::mutex> lock(mutex_);
			const std::size_t qsize = queue_.size();
			if (qsize == 0)
			{
				return 0;
			}

			std::size_t target = max_count;
			if (worker_count > 1)
			{
				target = (qsize <= worker_count)
					? 1
					: std::min(max_count, std::max<std::size_t>(1, qsize / worker_count));
			}

			count = std::min(target, qsize);
			for (std::size_t i = 0; i < count; ++i)
			{
				out.push_back(std::move(queue_.front()));
				queue_.pop_front();
			}
			should_chain_notify = check_notify_locked(queue_.size());
		}

		if (should_chain_notify)
		{
			condition_.notify_one();
		}
		return count;
	}

	/**
	 * @brief Removes all jobs from the queue without returning them.
	 * 
	 * Implementation details:
	 * - Discards all jobs immediately (destructors called automatically)
	 * - Uses deque::clear() for efficient bulk removal
	 * - Notifies all waiting threads since queue is now empty
	 * - More efficient than dequeue_batch() when jobs don't need to be processed
	 * 
	 * Use Cases:
	 * - Emergency shutdown (discard pending work)
	 * - Queue reset/reinitialization
	 * - Error recovery scenarios
	 * 
	 * @note Jobs are destroyed immediately, so any cleanup logic in job destructors will run
	 */
	auto job_queue::clear(void) -> void
	{
		bool has_waiters = false;
		{
			// Critical section: atomically clear all jobs
			std::scoped_lock<std::mutex> lock(mutex_);

			// Destroy all jobs in queue
			queue_.clear();
			atomic_size_.store(0, std::memory_order_release);
			pending_wakeups_ = 0;
			external_wakeups_ = 0;
			has_waiters = (waiters_ > 0);
		}

		// Wake waiting threads outside the lock if any
		if (has_waiters)
		{
			condition_.notify_all();
		}
	}

	/**
	 * @brief Checks if the queue contains any jobs.
	 * 
	 * Implementation details:
	 * - Thread-safe read operation using mutex
	 * - Snapshot in time (may change immediately after call)
	 * - Useful for non-blocking queue state checks
	 * 
	 * @note Result may be stale by the time caller uses it in multi-threaded environment
	 * 
	 * @return true if queue has no jobs, false if jobs are present
	 */
	auto job_queue::empty(void) const -> bool
	{
		return atomic_size_.load(std::memory_order_seq_cst) == 0;
	}

	/**
	 * @brief Signals the queue to stop accepting jobs and wake waiting threads.
	 *
	 * Implementation details:
	 * - Sets atomic stop flag to prevent new enqueue operations
	 * - Wakes all threads waiting in dequeue() operations
	 * - Those threads will then return with error instead of blocking
	 * - Used for coordinated shutdown of producer-consumer systems
	 *
	 * Shutdown Sequence:
	 * 1. Set stop flag (prevents new jobs)
	 * 2. Notify all waiting consumers
	 * 3. Waiting dequeue() calls return with error
	 * 4. Threads can then complete their shutdown process
	 *
	 * Thread Safety:
	 * - Safe to call from any thread
	 * - Idempotent operation (safe to call multiple times)
	 */
	auto job_queue::stop(void) -> void
	{
		{
			// Critical section: set stop flag under mutex
			std::scoped_lock<std::mutex> lock(mutex_);

			// Prevent new jobs from being added
			stop_.store(true);
			pending_wakeups_ = 0;
			external_wakeups_ = 0;
		}

		// Wake all threads waiting in dequeue() outside the lock
		condition_.notify_all();
	}


	/**
	 * @brief Returns the current number of jobs in the queue.
	 * 
	 * Implementation details:
	 * - Thread-safe read operation using mutex
	 * - Snapshot in time (may change immediately after call)
	 * - O(1) operation for std::deque
	 * 
	 * @note Result may be stale by the time caller uses it in multi-threaded environment
	 * 
	 * @return Number of jobs currently in the queue
	 */
	auto job_queue::size(void) const -> std::size_t
	{
		return atomic_size_.load(std::memory_order_relaxed);
	}

	/**
	 * @brief Get memory footprint statistics for debugging and monitoring.
	 *
	 * Implementation details:
	 * - Estimates total memory used by jobs in queue
	 * - Includes deque node overhead (platform-dependent)
	 * - Assumes average job size for pointer storage
	 * - Thread-safe operation using mutex
	 *
	 * Memory Estimation:
	 * - Job pointer: sizeof(std::unique_ptr<job>) per job
	 * - Deque node: ~40 bytes overhead per node (typical for std::deque)
	 * - Total = (pointer_size + node_overhead) * job_count
	 *
	 * Use Cases:
	 * - Detecting memory leaks (growing queue size)
	 * - Monitoring queue memory pressure
	 * - Setting memory-based thresholds for backpressure
	 *
	 * @return Structure containing memory usage estimates
	 */
	auto job_queue::get_memory_stats() const -> memory_stats
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		std::size_t job_count = queue_.size();

		// Estimate memory usage
		// std::unique_ptr<job> typically 8 bytes (pointer size)
		// std::deque node overhead varies by platform, typically 32-48 bytes
		constexpr std::size_t ptr_size = sizeof(std::unique_ptr<job>);
		constexpr std::size_t node_overhead = 40;  // Conservative estimate

		// Use traditional aggregate initialization for C++17 compatibility
		memory_stats stats;
		stats.queue_size_bytes = (ptr_size + node_overhead) * job_count;
		stats.pending_job_count = job_count;
		stats.node_overhead_bytes = node_overhead * job_count;
		return stats;
	}

	/**
	 * @brief Provides a string representation of the queue's current state.
	 *
	 * Implementation details:
	 * - Uses size() method to get current job count
	 * - Formats output using the formatter utility
	 * - Useful for logging and debugging purposes
	 *
	 * @return Formatted string showing current job count
	 */
	auto job_queue::to_string(void) const -> std::string
	{
		return utility_module::formatter::format("contained {} jobs", size());
	}

	// ============================================
	// Bounded queue functionality
	// ============================================

	/**
	 * @brief Checks if the queue has a size limit.
	 *
	 * @return true if max_size is set, false if unlimited
	 */
	auto job_queue::is_bounded() const -> bool
	{
		return max_size_.has_value();
	}

	/**
	 * @brief Gets the maximum queue size.
	 *
	 * @return The maximum size, or std::nullopt if unlimited
	 */
	auto job_queue::get_max_size() const -> std::optional<std::size_t>
	{
		return max_size_;
	}

	/**
	 * @brief Sets the maximum queue size.
	 *
	 * Note: This does not remove existing jobs if the queue is currently
	 * larger than the new max_size. It only affects future enqueue operations.
	 *
	 * @param max_size New maximum size (std::nullopt for unlimited)
	 */
	auto job_queue::set_max_size(std::optional<std::size_t> max_size) -> void
	{
		std::scoped_lock<std::mutex> lock(mutex_);
		max_size_ = max_size;
	}

	/**
	 * @brief Checks if the queue is at capacity.
	 *
	 * @return true if queue is at max_size (bounded and full), false otherwise
	 */
	auto job_queue::is_full() const -> bool
	{
		if (!max_size_.has_value())
		{
			return false;  // Unbounded queue is never full
		}
		return atomic_size_.load(std::memory_order_relaxed) >= max_size_.value();
	}

	// ============================================
	// Diagnostics support
	// ============================================

	/**
	 * @brief Inspects pending jobs in the queue without removing them.
	 *
	 * Implementation details:
	 * - Thread-safe operation using mutex
	 * - Creates job_info snapshots for each pending job
	 * - Does not modify the queue (read-only inspection)
	 * - Returns up to 'limit' jobs, or all if limit is 0
	 *
	 * Performance Characteristics:
	 * - O(min(limit, queue_size)) complexity
	 * - Single lock acquisition for entire inspection
	 * - Minimal overhead on normal queue operations
	 *
	 * @param limit Maximum number of jobs to inspect (0 = all)
	 * @return Vector of job_info for pending jobs
	 */
	auto job_queue::inspect_pending_jobs(std::size_t limit) const
		-> std::vector<diagnostics::job_info>
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		std::vector<diagnostics::job_info> result;
		auto count = (limit == 0) ? queue_.size() : std::min(limit, queue_.size());
		result.reserve(count);

		auto now = std::chrono::steady_clock::now();
		std::size_t index = 0;

		for (const auto& job_ptr : queue_)
		{
			if (limit > 0 && index >= limit)
			{
				break;
			}

			if (job_ptr == nullptr)
			{
				++index;
				continue;
			}

			diagnostics::job_info info;
			const auto enq_time = job_ptr->get_enqueue_time();
			info.job_id = job_ptr->get_job_id();
			info.job_name = job_ptr->get_name();
			info.status = diagnostics::job_status::pending;
			info.enqueue_time = enq_time;
			info.start_time = enq_time; // Not started yet

			// Calculate wait time (time since enqueue) when timestamp was recorded
			info.wait_time = (enq_time != std::chrono::steady_clock::time_point{})
				? std::chrono::duration_cast<std::chrono::nanoseconds>(now - enq_time)
				: std::chrono::nanoseconds{0};
			info.execution_time = std::chrono::nanoseconds{0}; // Not started yet

			result.push_back(std::move(info));
			++index;
		}

		return result;
	}

} // namespace kcenon::thread