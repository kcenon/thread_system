/**
 * @file thread_worker.h
 * @brief Specialized worker thread that processes jobs from a job_queue.
 *
 * @see thread_base For the base worker class
 * @see job_queue For the queue this worker consumes
 */

#pragma once

// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/thread_base.h>
#include <kcenon/thread/utils/formatter.h>
#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/core/cancellation_token.h>
#include <kcenon/thread/utils/convert_string.h>
#include <kcenon/thread/forward.h>
#include <kcenon/thread/interfaces/pool_queue_adapter.h>
#include <kcenon/thread/interfaces/thread_context.h>
#include "worker_policy.h"
#include <kcenon/thread/metrics/thread_pool_metrics.h>
#include <kcenon/thread/lockfree/work_stealing_deque.h>
#include <kcenon/thread/diagnostics/job_info.h>
#include <kcenon/thread/diagnostics/execution_event.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

// Forward declarations
namespace kcenon::thread::diagnostics
{
	class thread_pool_diagnostics;
}

namespace kcenon::thread
{
	class thread_pool;

	namespace detail
	{
		struct work_stealing_shared_state;
	}

	/**
	 * @class thread_worker
	 * @brief A specialized worker thread that processes jobs from a @c job_queue.
	 *
	 * The @c thread_worker class inherits from @c thread_base, leveraging its
	 * life-cycle control methods (@c start, @c stop, etc.) and provides an
	 * implementation for job processing using a shared @c job_queue. By overriding
	 * @c should_continue_work() and @c do_work(), it polls the queue for available
	 * jobs and executes them.
	 *
	 * ### Typical Usage
	 * @code
	 * auto my_queue = std::make_shared<job_queue>();
	 * auto worker   = std::make_unique<thread_worker>();
	 * worker->set_job_queue(my_queue);
	 * worker->start(); // Worker thread begins processing jobs
	 *
	 * // Enqueue jobs into my_queue...
	 *
	 * // Eventually...
	 * worker->stop();  // Waits for current job to finish, then stops
	 * @endcode
	 */
	class thread_worker : public thread_base
	{
	public:
		/**
		 * @brief Constructs a new @c thread_worker.
		 * @param use_time_tag If set to @c true, the worker measures per-job timing and
		 *                     logs/reports execution durations. Defaults to @c false for
		 *                     minimal per-job overhead.
		 * @param context Optional thread context for logging and monitoring (defaults to empty context).
		 *
		 * This flag can be used to measure job durations, implement logging with
		 * timestamps, or any other time-related features in your job processing.
		 * The context provides access to logging and monitoring services.
		 */
		thread_worker(const bool& use_time_tag = false,
		             const thread_context& context = thread_context());

		/**
		 * @brief Virtual destructor. Ensures the worker thread is stopped before destruction.
		 */
		virtual ~thread_worker(void);

		/**
		 * @brief Sets the @c job_queue that this worker should process.
		 * @param job_queue A shared pointer to the queue containing jobs.
		 *
		 * Once the queue is set and @c start() is called, the worker will repeatedly poll
		 * the queue for new jobs and process them.
		 */
		auto set_job_queue(std::shared_ptr<job_queue> job_queue) -> void;

		/**
		 * @brief Sets the @c pool_queue_adapter_interface that this worker should process.
		 * @param adapter A shared pointer to the queue adapter containing jobs.
		 *
		 * When the adapter wraps a @c job_queue (returns non-null from @c get_job_queue()),
		 * delegates to @c set_job_queue() to keep the zero-overhead mutex fast path.
		 */
		auto set_queue_adapter(std::shared_ptr<pool_queue_adapter_interface> adapter) -> void;

		/**
		 * @brief Sets the thread context for this worker.
		 * @param context The thread context providing access to logging and monitoring services.
		 */
		auto set_context(const thread_context& context) -> void;

        /**
         * @brief Provide shared metrics storage for this worker.
         */
        void set_metrics(std::shared_ptr<metrics::ThreadPoolMetrics> metrics);

		/**
		 * @brief Set the diagnostics instance for event tracing.
		 * @param diag Pointer to the diagnostics instance.
		 *
		 * When set, the worker will record execution events to the diagnostics
		 * instance if tracing is enabled. If nullptr, no events are recorded.
		 */
		void set_diagnostics(diagnostics::thread_pool_diagnostics* diag);

		/**
		 * @brief Set the diagnostics sampling rate.
		 * @param rate Record diagnostics events every Nth job (1 = every job).
		 *
		 * When rate > 1, only every Nth job records diagnostic events,
		 * reducing clock-read overhead while still providing representative data.
		 * The is_tracing_enabled() check remains the top-level gate.
		 */
		void set_diagnostics_sample_rate(std::uint32_t rate);

		/**
		 * @brief Record the owning pool's worker count for adaptive batch sizing.
		 * @param count Total number of workers sharing the queue.
		 */
		void set_pool_worker_count(std::size_t count) noexcept;

		/**
		 * @brief Set the worker policy for this worker.
		 * @param policy The worker policy configuration.
		 */
		void set_policy(const worker_policy& policy);

		/**
		 * @brief Get the current worker policy.
		 * @return The worker policy configuration.
		 */
		[[nodiscard]] const worker_policy& get_policy() const;

		/**
		 * @brief Get the local work-stealing deque for this worker.
		 * @return Pointer to the local deque (nullptr if work-stealing disabled).
		 *
		 * This deque is used for work-stealing: other workers can steal jobs
		 * from this worker's local deque when they are idle.
		 */
		[[nodiscard]] lockfree::work_stealing_deque<job*>* get_local_deque() noexcept;

		/**
		 * @brief Get shared ownership handle to this worker's local deque.
		 */
		[[nodiscard]] std::shared_ptr<lockfree::work_stealing_deque<job*>> get_local_deque_shared() const;

		/**
		 * @brief Associate this worker with its owning thread_pool for nested local pushes.
		 */
		void set_owner_pool(thread_pool* pool) noexcept;

		/**
		 * @brief Set the steal function for finding other workers' deques.
		 * @param steal_fn Function that returns a job to steal, or nullptr.
		 *
		 * The steal function is called when this worker's local deque and the
		 * global queue are both empty. It should try to steal work from other
		 * workers.
		 */
		void set_steal_function(std::function<job*(std::size_t)> steal_fn);

		/**
		 * @brief Set the batch steal function used to pull a chunk of jobs from peer deques.
		 */
		void set_steal_batch_function(
			std::function<std::size_t(std::size_t, std::vector<job*>&, std::size_t)> steal_batch_fn);

		/**
		 * @brief Share work-stealing policy runtime state with this worker.
		 */
		void set_work_stealing_state(std::shared_ptr<detail::work_stealing_shared_state> state);

		/**
		 * @brief Check whether caller supplied a custom single-item steal function.
		 */
		[[nodiscard]] bool has_custom_steal_function() const;

		/**
		 * @brief Check lock-free whether lazy work-stealing context has been allocated.
		 */
		[[nodiscard]] bool has_stealing_context() const noexcept;

		/**
		 * @brief Signal immediate stop so queued local jobs are skipped and drained.
		 */
		void request_immediate_stop() noexcept;

		/**
		 * @brief Destroy any unpopped/unstolen jobs left in this worker's local deque.
		 * @return Number of jobs drained and destroyed.
		 *
		 * @note Caller must ensure the worker thread and all peer thieves have stopped.
		 */
		auto drain_local_deque() noexcept -> std::size_t;

		/**
		 * @brief Fast check (valid only on this worker's thread) whether local push is active.
		 */
		[[nodiscard]] bool is_local_push_enabled() const noexcept;

		/**
		 * @brief Return the thread_worker currently executing a burst on this thread, or nullptr.
		 */
		[[nodiscard]] static auto current_worker() noexcept -> thread_worker*;

		/**
		 * @brief Return the owning thread_pool for the worker executing on this thread, or nullptr.
		 */
		[[nodiscard]] static auto current_pool() noexcept -> thread_pool*;

		/**
		 * @brief Get the worker ID.
		 * @return The unique ID for this worker instance.
		 */
		[[nodiscard]] std::size_t get_worker_id() const;

		/**
		 * @brief Gets the thread context for this worker.
		 * @return The thread context providing access to logging and monitoring services.
		 */
		[[nodiscard]] auto get_context(void) const -> const thread_context&;

		/**
		 * @brief Checks if the worker is currently idle (not processing a job).
		 * @return @c true if the worker is idle (waiting for jobs), @c false if actively processing.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Uses atomic operations for lock-free access
		 * - Provides snapshot of current state (may change immediately after return)
		 *
		 * Use Cases:
		 * - Thread pool statistics and monitoring
		 * - Load balancing decisions
		 * - Performance analysis
		 */
		[[nodiscard]] bool is_idle() const noexcept;

		/**
		 * @brief Gets the total number of jobs successfully completed by this worker.
		 * @return Count of successfully completed jobs.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Uses atomic load with relaxed memory ordering
		 */
		[[nodiscard]] std::uint64_t get_jobs_completed() const noexcept;

		/**
		 * @brief Gets the total number of jobs that failed during execution.
		 * @return Count of failed jobs.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Uses atomic load with relaxed memory ordering
		 */
		[[nodiscard]] std::uint64_t get_jobs_failed() const noexcept;

		/**
		 * @brief Gets the total time spent executing jobs (busy time).
		 * @return Duration of busy time in nanoseconds.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Uses atomic load with relaxed memory ordering
		 */
		[[nodiscard]] std::chrono::nanoseconds get_total_busy_time() const noexcept;

		/**
		 * @brief Gets the total time spent waiting for jobs (idle time).
		 * @return Duration of idle time in nanoseconds.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Uses atomic load with relaxed memory ordering
		 */
		[[nodiscard]] std::chrono::nanoseconds get_total_idle_time() const noexcept;

		/**
		 * @brief Gets the time when the worker entered its current state.
		 * @return Time point when current state was entered.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Uses atomic load with acquire memory ordering
		 */
		[[nodiscard]] std::chrono::steady_clock::time_point get_state_since() const noexcept;

		/**
		 * @brief Gets information about the currently executing job.
		 * @return Optional job_info if a job is currently executing, std::nullopt otherwise.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Provides snapshot of current state
		 */
		[[nodiscard]] std::optional<diagnostics::job_info> get_current_job_info() const noexcept;

	protected:
		/**
		 * @brief Determines if there are jobs available in the queue to continue working on.
		 * @return @c true if there is work in the queue, @c false otherwise.
		 *
		 * Called in the thread's main loop (defined by @c thread_base) to decide if
		 * @c do_work() should be invoked. Returns @c true if the job queue is not empty;
		 * otherwise, @c false.
		 */
		[[nodiscard]] auto should_continue_work() const -> bool override;

		/**
		 * @brief Resets cancelled worker token before restarting the thread.
		 */
		auto before_start() -> common::VoidResult override;

		/**
		 * @brief Releases worker-cached queue handle after the thread exits.
		 */
		auto after_stop() -> common::VoidResult override;

		/**
		 * @brief Processes one or more jobs from the queue.
		 * @return @c common::VoidResult containing an error if the work fails, or success value otherwise.
		 *
		 * This method fetches a job from the queue (if available), executes it, and
		 * may repeat depending on the implementation. If any job fails, an error
		 * is returned. Otherwise, return a success value.
		 */
		auto do_work() -> common::VoidResult override;

		/**
		 * @brief Called when the worker is requested to stop.
		 *
		 * Overrides the base class hook to propagate cancellation to the currently
		 * executing job (if any). This allows jobs to cooperatively cancel when the
		 * worker thread is stopped.
		 *
		 * Thread Safety:
		 * - Called from thread requesting stop (not worker thread)
		 * - Safe concurrent access with do_work() via atomic operations
		 */
		auto on_stop_requested() -> void override;

	private:
		/**
		 * @brief Static counter for generating unique worker IDs.
		 */
		static std::atomic<std::size_t> next_worker_id_;

		/**
		 * @brief Unique ID for this worker instance.
		 */
		std::size_t worker_id_{0};

		/**
		 * @brief Indicates whether to use time tags or timestamps for job processing.
		 *
		 * When @c true, the worker might record timestamps (e.g., job start/end times)
		 * or log them for debugging/monitoring. The exact usage depends on the
		 * job and override details in derived classes.
		 */
		bool use_time_tag_;

		/**
		 * @brief A shared pointer to the job queue from which this worker obtains jobs.
		 *
		 * Multiple workers can share the same queue, enabling concurrent processing
		 * of queued jobs.
		 */
		std::shared_ptr<job_queue> job_queue_;

		/**
		 * @brief Optional queue adapter used when job_queue_ is null (policy/adaptive/lock-free queues).
		 */
		std::shared_ptr<pool_queue_adapter_interface> queue_adapter_;

		/**
		 * @brief The thread context providing access to logging and monitoring services.
		 *
		 * This context enables the worker to log messages and report metrics
		 * through the configured services.
		 */
		thread_context context_;

        /**
         * @brief Shared metrics aggregator provided by the owning thread pool.
         */
        std::shared_ptr<metrics::ThreadPoolMetrics> metrics_;

		/**
		 * @brief Pointer to the diagnostics instance for event tracing.
		 *
		 * When set, the worker records execution events if tracing is enabled.
		 * Raw pointer because the diagnostics outlives the worker; atomic for
		 * thread-safe lazy initialization from thread_pool::diagnostics().
		 */
		std::atomic<diagnostics::thread_pool_diagnostics*> diagnostics_{nullptr};

		/**
		 * @brief Cancellation token for this worker.
		 *
		 * This token is propagated to jobs during execution, allowing them to
		 * cooperatively cancel when the worker is stopped. The token is cancelled
		 * in on_stop_requested().
		 */
		cancellation_token worker_cancellation_token_;

		/**
		 * @brief Diagnostics sampling rate (record every Nth job).
		 *
		 * Default is 1 (every job) for backward compatibility.
		 */
		std::atomic<std::uint32_t> diagnostics_sample_rate_{1};

		/**
		 * @brief Counter for diagnostics sampling.
		 *
		 * Incremented on each job execution. Diagnostics events are recorded
		 * when (diagnostics_counter_ % diagnostics_sample_rate_ == 0).
		 */
		std::uint64_t diagnostics_counter_{0};

		/**
		 * @brief Pointer to the currently executing job.
		 *
		 * This is set atomically at the start of job execution and cleared when
		 * the job completes. Used by on_stop_requested() to cancel the running job.
		 *
		 * Memory Ordering:
		 * - Release when storing (ensures job state visible to cancellation thread)
		 * - Acquire when loading (ensures we see the correct job state)
		 *
		 * @note Raw pointer used because we don't own the job (it's owned by unique_ptr
		 *       in do_work()). Safe because job lifetime is guaranteed during execution.
		 */
		mutable std::atomic<job*> current_job_{nullptr};

		/**
		 * @brief Indicates whether the worker is currently idle (not processing a job).
		 *
		 * This flag is set to true when the worker is waiting for jobs and false
		 * when actively processing a job. Updated atomically for thread-safe access.
		 *
		 * Memory Ordering:
		 * - Relaxed ordering sufficient (no synchronization dependencies)
		 * - Value is advisory only (race conditions between check and state change are acceptable)
		 *
		 * @note Used by thread pool for statistics and monitoring purposes.
		 */
		std::atomic<bool> is_idle_{true};

		/**
		 * @brief Total number of jobs successfully completed by this worker.
		 *
		 * Incremented atomically after each successful job execution.
		 */
		std::atomic<std::uint64_t> jobs_completed_{0};

		/**
		 * @brief Total number of jobs that failed during execution.
		 *
		 * Incremented atomically when a job's do_work() returns an error.
		 */
		std::atomic<std::uint64_t> jobs_failed_{0};

		/**
		 * @brief Total time spent executing jobs (busy time) in nanoseconds.
		 *
		 * Accumulated after each job execution with the job's execution duration.
		 */
		std::atomic<std::uint64_t> total_busy_time_ns_{0};

		/**
		 * @brief Total time spent waiting for jobs (idle time) in nanoseconds.
		 *
		 * Accumulated when transitioning from idle to busy state.
		 */
		std::atomic<std::uint64_t> total_idle_time_ns_{0};

		/**
		 * @brief Time point when the worker entered its current state.
		 *
		 * Updated when transitioning between idle and busy states.
		 * Used to calculate current state duration.
		 */
		std::atomic<std::chrono::steady_clock::time_point::rep> state_since_rep_{
			std::chrono::steady_clock::now().time_since_epoch().count()
		};

		/**
		 * @brief Time point when the current job started executing.
		 *
		 * Used to track job execution time for diagnostics.
		 * Only valid when a job is currently executing.
		 */
		std::chrono::steady_clock::time_point current_job_start_time_;

		/**
		 * @brief Mutex protecting job queue replacement.
		 *
		 * This mutex synchronizes access to job_queue_ during replacement operations
		 * to prevent race conditions between do_work(), set_job_queue(), and should_continue_work().
		 *
		 * @note Marked mutable to allow locking in const methods like should_continue_work().
		 * The const qualifier applies to the logical state, not the mutex itself.
		 */
		mutable std::mutex queue_mutex_;

		/**
		 * @brief Condition variable for queue replacement synchronization.
		 *
		 * Used to wait for current job completion before replacing the queue.
		 */
		std::condition_variable queue_cv_;

		/**
		 * @brief Indicates whether queue replacement is in progress.
		 *
		 * When true, the worker thread should wait before accessing the queue.
		 * Protected by queue_mutex_.
		 */
		bool queue_being_replaced_{false};

		/**
		 * @brief Mutex synchronizing sentinel inspection on @c current_job_ during cancellation/diagnostics.
		 */
		mutable std::mutex current_job_mutex_;

		/**
		 * @brief Forward declaration for lazy work-stealing state bundle.
		 */
		struct stealing_context;

		/**
		 * @brief Monotonic generation incremented when @c job_queue_ is replaced.
		 */
		std::atomic<std::uint64_t> queue_generation_{0};

		/**
		 * @brief Worker-thread cache of @c job_queue_ to avoid locking @c queue_mutex_ on every do_work().
		 */
		std::shared_ptr<job_queue> worker_cached_queue_;

		/**
		 * @brief Worker-thread cache of @c queue_adapter_ synced under @c queue_mutex_.
		 */
		std::shared_ptr<pool_queue_adapter_interface> worker_cached_adapter_;

		/**
		 * @brief Generation corresponding to @c worker_cached_queue_.
		 */
		std::uint64_t worker_cached_generation_{0};

		/**
		 * @brief Worker-thread cache of @c worker_cancellation_token_ synced under @c queue_mutex_.
		 */
		cancellation_token worker_cached_token_{cancellation_token::create_empty()};

		/**
		 * @brief Lock-free hint checked by batch drain loop when queue replacement begins.
		 */
		std::atomic<bool> queue_replacement_pending_{false};

		/**
		 * @brief Worker policy configuration.
		 *
		 * Controls worker behavior including work-stealing settings.
		 */
		worker_policy policy_;

		/**
		 * @brief Lazy work-stealing state bundle (null until work-stealing is configured).
		 */
		std::unique_ptr<stealing_context> stealing_;

		/**
		 * @brief Atomic pointer to @c stealing_ (null until work-stealing is configured).
		 */
		std::atomic<stealing_context*> stealing_ptr_{nullptr};

		/**
		 * @brief Function to steal work from other workers.
		 *
		 * This function is provided by the thread pool and returns a stolen
		 * job from another worker's deque, or nullptr if no work available.
		 */
		std::function<job*(std::size_t)> steal_function_;

		/**
		 * @brief Counter for round-robin steal victim selection.
		 */
		std::size_t steal_victim_index_{0};

		/**
		 * @brief Persistent batch scratch buffer reused across do_work() calls to
		 *        avoid per-poll std::deque heap allocations on libstdc++.
		 */
		std::vector<std::unique_ptr<job>> batch_buffer_;

		/**
		 * @brief Number of workers in the owning pool (for adaptive batch sizing).
		 */
		std::atomic<std::size_t> pool_worker_count_{1};

		/**
		 * @brief Atomically replaces job_queue_ / queue_adapter_ after waiting for active job completion.
		 */
		auto replace_queue(
			std::shared_ptr<job_queue> next_queue,
			std::shared_ptr<pool_queue_adapter_interface> next_adapter) -> void;

		/**
		 * @brief Try to get a job from local deque first, then global queue.
		 * @return A unique_ptr to the job, or nullptr if no work available.
		 */
		[[nodiscard]] std::unique_ptr<job> try_get_job();

		/**
		 * @brief Try to steal work from other workers.
		 * @return A unique_ptr to the stolen job, or nullptr if stealing failed.
		 */
		[[nodiscard]] std::unique_ptr<job> try_steal_work();

		/**
		 * @brief Executes one burst item and updates timing, tracing, cancellation, and metrics.
		 */
		auto execute_job_item(std::unique_ptr<job>& current_job,
		                      const cancellation_token& local_worker_token,
		                      bool log_debug,
		                      bool has_monitoring,
		                      std::optional<common::VoidResult>& last_error) -> void;

		/**
		 * @brief Work-stealing execution path kept out of @c do_work() to avoid stack/register bloat
		 *        on default non-stealing workers.
		 */
		[[nodiscard]] auto do_work_with_stealing(stealing_context* sc) -> common::VoidResult;
	};
} // namespace kcenon::thread

// ----------------------------------------------------------------------------
// Formatter specializations for thread_worker
// ----------------------------------------------------------------------------

/**
 * @brief Specialization of std::formatter for @c kcenon::thread::thread_worker.
 *
 * Allows @c thread_worker objects to be formatted as strings using C++20 std::format.
 *
 * ### Example
 * @code
 * auto worker = std::make_unique<kcenon::thread::thread_worker>();
 * std::string output = std::format("Worker status: {}", *worker);
 * @endcode
 */
template <>
struct std::formatter<kcenon::thread::thread_worker> : std::formatter<std::string_view>
{
	/**
	 * @brief Formats a @c thread_worker object as a string.
	 * @tparam FormatContext The type of the format context.
	 * @param item The @c thread_worker to format.
	 * @param ctx  The format context for output.
	 * @return An iterator to the end of the formatted output.
	 */
	template <typename FormatContext>
	auto format(const kcenon::thread::thread_worker& item, FormatContext& ctx) const
	{
		return std::formatter<std::string_view>::format(item.to_string(), ctx);
	}
};

/**
 * @brief Specialization of std::formatter for wide-character @c kcenon::thread::thread_worker.
 *
 * Enables wide-string formatting of @c thread_worker objects using C++20 std::format.
 */
template <>
struct std::formatter<kcenon::thread::thread_worker, wchar_t>
	: std::formatter<std::wstring_view, wchar_t>
{
	/**
	 * @brief Formats a @c thread_worker object as a wide string.
	 * @tparam FormatContext The type of the format context.
	 * @param item The @c thread_worker to format.
	 * @param ctx  The wide-character format context for output.
	 * @return An iterator to the end of the formatted output.
	 */
	template <typename FormatContext>
	auto format(const kcenon::thread::thread_worker& item, FormatContext& ctx) const
	{
		auto str = item.to_string();
		auto wstr = utility_module::convert_string::to_wstring(str);
		return std::formatter<std::wstring_view, wchar_t>::format(wstr, ctx);
	}
};
