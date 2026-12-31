// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_logger.h>
#include <kcenon/thread/utils/formatter.h>
#include <kcenon/thread/diagnostics/thread_pool_diagnostics.h>
#include <kcenon/thread/adapters/job_queue_adapter.h>
#include <kcenon/thread/pool_policies/work_stealing_pool_policy.h>

#include <algorithm>

using namespace utility_module;

/**
 * @file thread_pool.cpp
 * @brief Implementation of the thread pool class for managing multiple worker threads.
 *
 * This file contains the implementation of the thread_pool class, which coordinates
 * multiple worker threads processing jobs from a shared queue. The pool supports
 * adaptive queue strategies for optimal performance under varying load conditions.
 */

#if defined(__GNUC__) || defined(__clang__)
	#define KCENON_POOL_NOINLINE [[gnu::noinline]]
#elif defined(_MSC_VER)
	#define KCENON_POOL_NOINLINE __declspec(noinline)
#else
	#define KCENON_POOL_NOINLINE
#endif

namespace kcenon::thread {
// Support both old (namespace common) and new (namespace kcenon::common) versions
// When inside namespace kcenon::thread, 'common' resolves to kcenon::common
#if KCENON_HAS_COMMON_EXECUTOR
namespace common_ns = common;
#endif

// Initialize static member
std::atomic<std::uint32_t> thread_pool::next_pool_instance_id_{0};

namespace {
struct steal_victim_entry {
    std::size_t worker_id{0};
    std::shared_ptr<lockfree::work_stealing_deque<job*>> deque;
};

struct steal_table_snapshot {
    std::vector<steal_victim_entry> entries;
    steal_policy policy{steal_policy::random};
    std::shared_ptr<detail::work_stealing_shared_state> state;
};
} // namespace

struct thread_pool::stealing_coordinator {
    worker_policy policy{};
    bool has_worker_policy{false};
    std::shared_ptr<detail::work_stealing_shared_state> work_stealing_state;
    mutable std::mutex steal_table_mutex;
    std::shared_ptr<const steal_table_snapshot> steal_table;
    std::atomic<std::uint64_t> steal_table_generation{0};
};
/**
 * @brief Constructs a thread pool with a mutex-based job queue.
 *
 * Implementation details:
 * - Initializes with provided thread title for identification
 * - Creates a job_queue (mutex-based FIFO) that the workers share
 * - Pool starts in stopped state (start_pool_ = false)
 * - No workers are initially assigned (workers_ is empty)
 * - Stores thread context for logging and monitoring
 * - Creates pool-level cancellation token for hierarchical cancellation
 *
 * Queue:
 * - The pool does not use adaptive_job_queue or a lock-free queue
 * - Another job_queue can be given to the constructor that takes a custom queue
 * - A pool built with a policy_queue adapter does not accept workers yet (see
 *   enqueue(std::unique_ptr<thread_worker>&&))
 *
 * @param thread_title Descriptive name for this thread pool instance
 * @param context Thread context providing logging and monitoring services
 */
thread_pool::thread_pool(const std::string& thread_title, const thread_context& context)
    : thread_title_(thread_title)
    , pool_instance_id_(next_pool_instance_id_.fetch_add(1))
    , start_pool_(false)
    , job_queue_(std::make_shared<kcenon::thread::job_queue>())
    , context_(context)
    , pool_cancellation_token_(cancellation_token::create_empty())
    , metrics_service_(std::make_shared<metrics::metrics_service>()) {
    // Report initial pool registration if monitoring is available
    if (context_.monitoring()) {
        common::interfaces::thread_pool_metrics initial_metrics(thread_title_, pool_instance_id_);
        initial_metrics.worker_threads.value = 0;
        context_.update_thread_pool_metrics(thread_title_, pool_instance_id_, initial_metrics);
    }
}

/**
 * @brief Constructs a thread pool with a custom job queue.
 *
 * Implementation details:
 * - Initializes with provided thread title for identification
 * - Uses the provided custom job queue (e.g., backpressure_job_queue)
 * - Pool starts in stopped state (start_pool_ = false)
 * - No workers are initially assigned (workers_ is empty)
 * - Stores thread context for logging and monitoring
 * - Creates pool-level cancellation token for hierarchical cancellation
 *
 * @param thread_title Descriptive name for this thread pool instance
 * @param custom_queue Custom job queue implementation
 * @param context Thread context providing logging and monitoring services
 */
thread_pool::thread_pool(const std::string& thread_title,
                         std::shared_ptr<job_queue> custom_queue,
                         const thread_context& context)
    : thread_title_(thread_title)
    , pool_instance_id_(next_pool_instance_id_.fetch_add(1))
    , start_pool_(false)
    , job_queue_(std::move(custom_queue))
    , context_(context)
    , pool_cancellation_token_(cancellation_token::create_empty())
    , metrics_service_(std::make_shared<metrics::metrics_service>()) {
    // Report initial pool registration if monitoring is available
    if (context_.monitoring()) {
        common::interfaces::thread_pool_metrics initial_metrics(thread_title_, pool_instance_id_);
        initial_metrics.worker_threads.value = 0;
        context_.update_thread_pool_metrics(thread_title_, pool_instance_id_, initial_metrics);
    }
}

/**
 * @brief Constructs a thread pool with a policy_queue adapter.
 *
 * Implementation details:
 * - Initializes with provided thread title for identification
 * - Uses the provided queue adapter for queue operations
 * - If adapter wraps a job_queue, extracts it for backward compatibility
 * - Pool starts in stopped state (start_pool_ = false)
 * - No workers are initially assigned (workers_ is empty)
 * - Stores thread context for logging and monitoring
 * - Creates pool-level cancellation token for hierarchical cancellation
 *
 * @param thread_title Descriptive name for this thread pool instance
 * @param queue_adapter Queue adapter wrapping job_queue or policy_queue
 * @param context Thread context providing logging and monitoring services
 */
thread_pool::thread_pool(const std::string& thread_title,
                         std::unique_ptr<pool_queue_adapter_interface> queue_adapter,
                         const thread_context& context)
    : thread_title_(thread_title)
    , pool_instance_id_(next_pool_instance_id_.fetch_add(1))
    , start_pool_(false)
    , job_queue_(queue_adapter ? queue_adapter->get_job_queue() : nullptr)
    , queue_adapter_(std::move(queue_adapter))
    , context_(context)
    , pool_cancellation_token_(cancellation_token::create_empty())
    , metrics_service_(std::make_shared<metrics::metrics_service>()) {
    // Report initial pool registration if monitoring is available
    if (context_.monitoring()) {
        common::interfaces::thread_pool_metrics initial_metrics(thread_title_, pool_instance_id_);
        initial_metrics.worker_threads.value = 0;
        context_.update_thread_pool_metrics(thread_title_, pool_instance_id_, initial_metrics);
    }
}

/**
 * @brief Destroys the thread pool, ensuring all workers are stopped.
 *
 * Implementation details:
 * - Checks if static destruction is in progress to avoid SDOF
 * - Uses stop_unsafe() during static destruction (no logging)
 * - Uses regular stop() during normal destruction
 * - Workers will complete current jobs before terminating
 * - Prevents resource leaks from running threads
 *
 * @see stop_unsafe() for the logging-free shutdown variant
 * @see thread_logger::is_shutting_down() for shutdown detection
 */
thread_pool::~thread_pool() {
    // Check if we're in static destruction phase
    // During static destruction, logger/monitoring singletons may already be destroyed
    if (thread_logger::is_shutting_down()) {
        // Minimal cleanup without logging to avoid SDOF
        stop_unsafe();
    } else {
        stop();
    }
}

/**
 * @brief Returns a shared pointer to this thread pool instance.
 *
 * Implementation details:
 * - Uses std::enable_shared_from_this for safe shared_ptr creation
 * - Required for passing pool reference to workers or other components
 * - Ensures proper lifetime management in multi-threaded environment
 *
 * @return Shared pointer to this thread_pool
 */
auto thread_pool::get_ptr(void) -> std::shared_ptr<thread_pool> {
    return this->shared_from_this();
}

/**
 * @brief Starts all worker threads in the pool.
 *
 * Implementation details:
 * - Validates that workers have been added to the pool
 * - Starts each worker thread individually
 * - If any worker fails to start, stops all workers and returns error
 * - Sets start_pool_ flag to true on successful startup
 * - Workers begin processing jobs from the shared queue immediately
 *
 * Startup Sequence:
 * 1. Check that workers exist
 * 2. Start each worker sequentially
 * 3. On failure: stop all workers and return error message
 * 4. On success: mark pool as started
 *
 * Error Handling:
 * - All-or-nothing startup (if one fails, all stop)
 * - Provides detailed error message from failed worker
 * - Ensures consistent pool state (either all running or all stopped)
 *
 * @return std::nullopt on success, error message on failure
 */
auto thread_pool::start(void) -> common::VoidResult {
    // Acquire lock to check workers_ safely
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    // Check if pool is already running
    // Use acquire to ensure we see all previous modifications to pool state
    if (start_pool_.load(std::memory_order_acquire)) {
        return common::error_info{static_cast<int>(error_code::thread_already_running), "thread pool is already running", "thread_system"};
    }

    // Validate that workers have been added
    if (workers_.empty()) {
        return common::error_info{static_cast<int>(error_code::invalid_argument), "no workers to start", "thread_system"};
    }

    // Handle queue initialization for restart scenarios
    // The approach differs based on whether we're using job_queue or queue_adapter
    if (queue_adapter_) {
        // Using queue_adapter (policy_queue, adaptive, lock-free, or wrapped job_queue)
        if (queue_adapter_->is_stopped() && !queue_adapter_->reset_stop()) {
            // Legacy non-restartable adapters (e.g., job_queue_adapter) require pool recreation
            return common::error_info{
                static_cast<int>(error_code::queue_stopped),
                "queue is stopped; create a new thread_pool instance for restart",
                "thread_system"};
        }
        // Update job_queue_ reference if adapter wraps a job_queue
        job_queue_ = queue_adapter_->get_job_queue();
    } else if (job_queue_ == nullptr || job_queue_->is_stopped()) {
        // Create fresh job queue for restart scenarios
        // Stopped queues cannot accept new jobs, so we must create a new instance
        job_queue_ = std::make_shared<kcenon::thread::job_queue>();

        // Update all workers with the new queue reference
        for (auto& worker : workers_) {
            worker->set_job_queue(job_queue_);
        }
    }

    // Create fresh pool cancellation token for restart scenarios
    // This ensures workers start with a non-cancelled token
    pool_cancellation_token_ = cancellation_token::create();
    metrics_service_->reset();

    // Attempt to start each worker
    for (auto& worker : workers_) {
        auto start_result = worker->start();
        if (start_result.is_err()) {
            // If any worker fails, stop all and return error
            stop();
            return start_result.error();
        }
    }

    // Mark pool as successfully started
    // Use release to ensure all previous modifications (worker starts, queue setup)
    // are visible to other threads before they see start_pool_ == true
    start_pool_.store(true, std::memory_order_release);

    return common::ok();
}

/**
 * @brief Returns the shared job queue used by all workers.
 *
 * Implementation details:
 * - Provides access to the adaptive job queue for external job submission
 * - Queue is shared among all workers for load balancing
 * - Adaptive queue automatically optimizes based on contention patterns
 *
 * @return Shared pointer to the job queue
 */
auto thread_pool::get_job_queue(void) -> std::shared_ptr<job_queue> {
    return job_queue_;
}

auto thread_pool::get_queue_adapter(void) const
    -> std::shared_ptr<pool_queue_adapter_interface> {
    return queue_adapter_;
}

const metrics::ThreadPoolMetrics& thread_pool::metrics() const noexcept {
    return metrics_service_->basic_metrics();
}

void thread_pool::reset_metrics() {
    metrics_service_->reset();
}

void thread_pool::set_enhanced_metrics_enabled(bool enabled) {
    std::size_t worker_count = 0;
    {
        std::scoped_lock<std::mutex> lock(workers_mutex_);
        worker_count = workers_.size();
    }
    metrics_service_->set_enhanced_metrics_enabled(enabled, worker_count);
}

bool thread_pool::is_enhanced_metrics_enabled() const {
    return metrics_service_->is_enhanced_metrics_enabled();
}

const metrics::EnhancedThreadPoolMetrics& thread_pool::enhanced_metrics() const {
    return metrics_service_->enhanced_metrics();
}

metrics::EnhancedSnapshot thread_pool::enhanced_metrics_snapshot() const {
    return metrics_service_->enhanced_snapshot();
}

/**
 * @brief Adds a single job to the thread pool for processing.
 *
 * Implementation details:
 * - Validates job pointer before submission
 * - Validates queue availability
 * - Delegates to adaptive job queue for optimal scheduling
 * - Job will be processed by next available worker thread
 *
 * Queue Behavior:
 * - Adaptive queue automatically selects best strategy (mutex/lock-free)
 * - Jobs are processed in FIFO order within the selected strategy
 * - Workers are notified when jobs become available
 *
 * Thread Safety:
 * - Safe to call from multiple threads simultaneously
 * - Adaptive queue handles contention efficiently
 *
 * @param job Unique pointer to job (ownership transferred)
 * @return std::nullopt on success, error message on failure
 */
auto thread_pool::enqueue(std::unique_ptr<job>&& job) -> common::VoidResult {
    // Validate inputs
    if (job == nullptr) {
        return common::error_info{static_cast<int>(error_code::invalid_argument), "job is null", "thread_system"};
    }

    if (work_stealing_enabled_.load(std::memory_order_relaxed)) [[unlikely]] {
        if (try_enqueue_local(job)) {
            return common::ok();
        }
    }

    // Check queue availability and stopped state
    // Supports both queue_adapter_ (policy/adaptive/lockfree) and job_queue_ (legacy)
    if (queue_adapter_) {
        const bool measure_latency = metrics_service_->is_enhanced_metrics_enabled();
        const auto start_time = measure_latency ? std::chrono::steady_clock::now()
                                                : std::chrono::steady_clock::time_point{};

        auto enqueue_result = queue_adapter_->enqueue(std::move(job));
        if (enqueue_result.is_err()) {
            if (enqueue_result.error().code == static_cast<int>(error_code::queue_stopped)) {
                return common::error_info{
                    static_cast<int>(error_code::queue_stopped),
                    "thread pool is stopped",
                    "thread_system"
                };
            }
            metrics_service_->record_submission();
            return enqueue_result.error();
        }

        metrics_service_->record_submission();
        if (measure_latency) {
            const auto latency = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start_time);
            metrics_service_->record_enqueue_with_latency(latency);
            metrics_service_->record_queue_depth(queue_adapter_->size());
        } else {
            metrics_service_->record_enqueue();
        }
        return common::ok();
    }

    if (job_queue_ == nullptr) {
        return common::error_info{static_cast<int>(error_code::resource_allocation_failed), "job queue is null", "thread_system"};
    }
    if (job_queue_->is_stopped()) {
        return common::error_info{static_cast<int>(error_code::queue_stopped), "thread pool is stopped", "thread_system"};
    }

    // Record metrics and enqueue job
    metrics_service_->record_submission();

    // Basic counters are always collected; clock reads and queue-depth samples
    // are only useful when the optional enhanced metrics consume them.
    const bool measure_latency = metrics_service_->is_enhanced_metrics_enabled();
    const auto start_time = measure_latency ? std::chrono::steady_clock::now()
                                           : std::chrono::steady_clock::time_point{};

    auto enqueue_result = job_queue_->enqueue(std::move(job));
    if (enqueue_result.is_err()) {
        return enqueue_result.error();
    }

    if (measure_latency) {
        const auto latency = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start_time);
        metrics_service_->record_enqueue_with_latency(latency);
        metrics_service_->record_queue_depth(job_queue_->size());
    } else {
        metrics_service_->record_enqueue();
    }

    return common::ok();
}

auto thread_pool::enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs) -> common::VoidResult {
    if (jobs.empty()) {
        return common::error_info{static_cast<int>(error_code::invalid_argument), "jobs are empty", "thread_system"};
    }

    if (work_stealing_enabled_.load(std::memory_order_relaxed)) [[unlikely]] {
        common::VoidResult local_result = common::ok();
        if (try_enqueue_batch_local(jobs, local_result)) {
            return local_result;
        }
    }

    // Check queue availability and stopped state
    // Supports both queue_adapter_ (policy_queue) and job_queue_ (legacy)
    if (queue_adapter_) {
        if (queue_adapter_->is_stopped()) {
            return common::error_info{static_cast<int>(error_code::queue_stopped), "thread pool is stopped", "thread_system"};
        }
    } else if (job_queue_ == nullptr) {
        return common::error_info{static_cast<int>(error_code::resource_allocation_failed), "job queue is null", "thread_system"};
    } else if (job_queue_->is_stopped()) {
        return common::error_info{static_cast<int>(error_code::queue_stopped), "thread pool is stopped", "thread_system"};
    }

    const auto batch_size = jobs.size();
    metrics_service_->record_submission(batch_size);

    // Basic counters are always collected; clock reads and queue-depth samples
    // are only useful when the optional enhanced metrics consume them.
    const bool measure_latency = metrics_service_->is_enhanced_metrics_enabled();
    const auto start_time = measure_latency ? std::chrono::steady_clock::now()
                                           : std::chrono::steady_clock::time_point{};

    if (queue_adapter_) {
        auto enqueue_result = queue_adapter_->enqueue_batch(std::move(jobs));
        if (enqueue_result.is_err()) {
            return enqueue_result.error();
        }
    } else {
        auto enqueue_result = job_queue_->enqueue_batch(std::move(jobs));
        if (enqueue_result.is_err()) {
            return enqueue_result.error();
        }
    }

    if (measure_latency) {
        const auto latency = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start_time);
        metrics_service_->record_enqueue_with_latency(latency, batch_size);
        const auto queue_size = queue_adapter_ ? queue_adapter_->size() : job_queue_->size();
        metrics_service_->record_queue_depth(queue_size);
    } else {
        metrics_service_->record_enqueue(batch_size);
    }

    return common::ok();
}

auto thread_pool::enqueue(std::unique_ptr<thread_worker>&& worker) -> common::VoidResult {
    if (worker == nullptr) {
        return common::error_info{static_cast<int>(error_code::invalid_argument), "worker is null", "thread_system"};
    }

    // Resolve worker backend: prefer concrete job_queue fast path when available,
    // otherwise bind the shared pool_queue_adapter_interface.
    std::shared_ptr<job_queue> worker_queue;
    std::shared_ptr<pool_queue_adapter_interface> worker_adapter;
    if (queue_adapter_) {
        worker_queue = queue_adapter_->get_job_queue();
        if (!worker_queue) {
            worker_adapter = queue_adapter_;
        }
    } else if (job_queue_ == nullptr) {
        return common::error_info{static_cast<int>(error_code::resource_allocation_failed), "job queue is null", "thread_system"};
    } else {
        worker_queue = job_queue_;
    }

    if (worker_queue) {
        worker->set_job_queue(worker_queue);
    } else {
        worker->set_queue_adapter(worker_adapter);
    }
    worker->set_context(context_);
    worker->set_metrics(metrics_service_->get_basic_metrics());
    if (auto* diag = diagnostics_ptr_.load(std::memory_order_acquire)) {
        worker->set_diagnostics(diag);
        worker->set_diagnostics_sample_rate(diag->get_config().event_sample_rate);
    }

    // Acquire lock before checking start_pool_ and adding worker
    // This prevents race condition with stop():
    // - stop() acquires workers_mutex_ after atomically setting start_pool_ to false
    // - If we check start_pool_ while holding the lock, we ensure consistent state
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    const bool use_stealing =
        (steal_coordinator_ != nullptr) || worker->has_stealing_context();
    if (use_stealing) [[unlikely]] {
        worker->set_owner_pool(this);
        configure_worker_stealing_locked(*worker);
    }

    // Use memory_order_acquire to ensure we see all previous modifications
    // made by the thread that set start_pool_ to true (in start())
    bool is_running = start_pool_.load(std::memory_order_acquire);

    // Add worker to vector first, before starting
    // This ensures stop() will see and stop this worker if called concurrently
    workers_.emplace_back(std::move(worker));
    sync_worker_counts_locked();
    if (use_stealing) [[unlikely]] {
        rebuild_steal_table_locked();
    }

    // Only start the worker if pool is running
    // Since we hold workers_mutex_, stop() cannot proceed until we release it
    if (is_running) {
        auto start_result = workers_.back()->start();
        if (start_result.is_err()) {
            // Remove the worker we just added since it failed to start
            workers_.pop_back();
            sync_worker_counts_locked();
            if (use_stealing) [[unlikely]] {
                rebuild_steal_table_locked();
            }
            return start_result.error();
        }
    }

    return common::ok();
}

auto thread_pool::enqueue_batch(std::vector<std::unique_ptr<thread_worker>>&& workers)
    -> common::VoidResult {
    if (workers.empty()) {
        return common::error_info{static_cast<int>(error_code::invalid_argument), "workers are empty", "thread_system"};
    }

    for (const auto& worker : workers) {
        if (worker == nullptr) {
            return common::error_info{static_cast<int>(error_code::invalid_argument), "worker is null", "thread_system"};
        }
    }

    std::shared_ptr<job_queue> worker_queue;
    std::shared_ptr<pool_queue_adapter_interface> worker_adapter;
    if (queue_adapter_) {
        worker_queue = queue_adapter_->get_job_queue();
        if (!worker_queue) {
            worker_adapter = queue_adapter_;
        }
    } else if (job_queue_ == nullptr) {
        return common::error_info{static_cast<int>(error_code::resource_allocation_failed), "job queue is null", "thread_system"};
    } else {
        worker_queue = job_queue_;
    }

    // Acquire lock before processing workers
    // This ensures atomic check-and-add operation with respect to stop()
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    // Check pool running state once with acquire semantics
    bool is_running = start_pool_.load(std::memory_order_acquire);

    // Track the starting index for rollback in case of error
    std::size_t start_index = workers_.size();
    bool any_stealing = (steal_coordinator_ != nullptr);

    // Propagate diagnostics only if diagnostics() has already been initialized
    auto* diag = diagnostics_ptr_.load(std::memory_order_acquire);
    const auto sample_rate = diag ? diag->get_config().event_sample_rate : 1u;

    for (auto& worker : workers) {
        if (worker_queue) {
            worker->set_job_queue(worker_queue);
        } else {
            worker->set_queue_adapter(worker_adapter);
        }
        worker->set_context(context_);
        worker->set_metrics(metrics_service_->get_basic_metrics());
        if (any_stealing || worker->has_stealing_context()) [[unlikely]] {
            any_stealing = true;
            worker->set_owner_pool(this);
            configure_worker_stealing_locked(*worker);
        }
        if (diag) {
            worker->set_diagnostics(diag);
            worker->set_diagnostics_sample_rate(sample_rate);
        }

        // Add worker to vector first
        workers_.emplace_back(std::move(worker));

        // Only start if pool is running
        if (is_running) {
            auto start_result = workers_.back()->start();
            if (start_result.is_err()) {
                // Rollback: remove all workers added in this batch
                workers_.erase(workers_.begin() + static_cast<std::ptrdiff_t>(start_index),
                               workers_.end());
                sync_worker_counts_locked();
                if (any_stealing) [[unlikely]] {
                    rebuild_steal_table_locked();
                }
                return start_result.error();
            }
        }
    }

    sync_worker_counts_locked();
    if (any_stealing) [[unlikely]] {
        rebuild_steal_table_locked();
    }
    return common::ok();
}

auto thread_pool::stop(const bool& immediately_stop) -> common::VoidResult {
    // Use compare_exchange_strong to atomically check and set state
    // This prevents TOCTOU (Time-Of-Check-Time-Of-Use) race conditions
    // where multiple threads might call stop() simultaneously
    bool expected = true;
    if (!start_pool_.compare_exchange_strong(expected, false, std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
        // Pool is already stopped or being stopped by another thread
        return common::ok();
    }

    // At this point, we've atomically transitioned from running to stopped
    // and only this thread will execute the shutdown sequence

    // Cancel pool-level token to propagate cancellation to all workers and jobs
    // This triggers hierarchical cancellation:
    // 1. Pool token cancelled → linked worker tokens cancelled
    // 2. Worker tokens cancelled → running jobs receive cancellation signal
    pool_cancellation_token_.cancel();

    const bool has_stealing =
        work_stealing_enabled_.load(std::memory_order_relaxed) || (steal_coordinator_ != nullptr);

    if (immediately_stop && has_stealing) [[unlikely]] {
        std::scoped_lock<std::mutex> lock(workers_mutex_);
        for (auto& worker : workers_) {
            if (worker) {
                worker->request_immediate_stop();
            }
        }
    }

    // Stop the queue (supports both queue_adapter_ and job_queue_)
    if (queue_adapter_) {
        queue_adapter_->stop();
        if (immediately_stop) {
            queue_adapter_->clear();
        }
    } else if (job_queue_ != nullptr) {
        job_queue_->stop();
        if (immediately_stop) {
            job_queue_->clear();
        }
    }

    // Stop workers while holding lock to ensure consistent iteration
    // This is safe because worker->stop() only signals and joins threads,
    // it does not call back into thread_pool methods
    std::scoped_lock<std::mutex> lock(workers_mutex_);
    for (auto& worker : workers_) {
        auto stop_result = worker->stop();
        if (stop_result.is_err()) {
            context_.log(common::interfaces::log_level::error, formatter::format("error stopping worker: {}",
                                                             stop_result.error().message));
        }
    }
    if (has_stealing) [[unlikely]] {
        for (auto& worker : workers_) {
            if (worker) {
                (void)worker->drain_local_deque();
            }
        }
    }

    return common::ok();
}

/**
 * @brief Stops the thread pool without logging (for use during static destruction).
 *
 * This method performs the same shutdown sequence as stop() but without
 * any logging operations. It is specifically designed to be called from
 * the destructor when static destruction is in progress, preventing
 * Static Destruction Order Fiasco (SDOF) by avoiding access to potentially
 * destroyed logger/monitoring singletons.
 *
 * Implementation details:
 * - Same atomic state transition as stop()
 * - Cancels pool-level token for hierarchical cancellation
 * - Stops job queue without clearing (graceful shutdown)
 * - Stops all workers without logging errors
 * - noexcept guarantee for safe destructor use
 *
 * @return @c result_void containing an error on failure, or success value on success.
 */
auto thread_pool::stop_unsafe() noexcept -> common::VoidResult {
    // Use compare_exchange_strong to atomically check and set state
    // Same atomic transition as stop() to prevent race conditions
    bool expected = true;
    if (!start_pool_.compare_exchange_strong(expected, false, std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
        // Pool is already stopped or being stopped by another thread
        return common::ok();
    }

    // Cancel pool-level token to propagate cancellation to all workers and jobs
    pool_cancellation_token_.cancel();

    // Stop the queue (supports both queue_adapter_ and job_queue_)
    if (queue_adapter_) {
        queue_adapter_->stop();
    } else if (job_queue_ != nullptr) {
        job_queue_->stop();
    }

    // Stop workers while holding lock to ensure consistent iteration
    // No logging to avoid accessing potentially destroyed singletons
    std::scoped_lock<std::mutex> lock(workers_mutex_);
    for (auto& worker : workers_) {
        // Stop worker without checking result to avoid any potential exceptions
        // during static destruction
        worker->stop();
    }
    if (work_stealing_enabled_.load(std::memory_order_relaxed) || steal_coordinator_ != nullptr) {
        for (auto& worker : workers_) {
            if (worker) {
                (void)worker->drain_local_deque();
            }
        }
    }

    return common::ok();
}

auto thread_pool::to_string(void) const -> std::string {
    std::string format_string;

    // Use relaxed memory order for diagnostic/logging purposes
    // Exact state ordering is not critical for debug output
    formatter::format_to(std::back_inserter(format_string), "{} is {},\n", thread_title_,
                         start_pool_.load(std::memory_order_relaxed) ? "running" : "stopped");

    // Get queue string representation (supports both queue_adapter_ and job_queue_)
    std::string queue_str;
    if (queue_adapter_) {
        queue_str = queue_adapter_->to_string();
    } else if (job_queue_ != nullptr) {
        queue_str = job_queue_->to_string();
    } else {
        queue_str = "nullptr";
    }
    formatter::format_to(std::back_inserter(format_string), "\tjob_queue: {}\n\n", queue_str);

    // Protect workers_ access with lock
    std::scoped_lock<std::mutex> lock(workers_mutex_);
    formatter::format_to(std::back_inserter(format_string), "\tworkers: {}\n", workers_.size());
    for (const auto& worker : workers_) {
        formatter::format_to(std::back_inserter(format_string), "\t{}\n", worker->to_string());
    }

    return format_string;
}

auto thread_pool::get_context(void) const -> const thread_context& {
    return context_;
}

std::uint32_t thread_pool::get_pool_instance_id() const {
    return pool_instance_id_;
}

void thread_pool::report_metrics() {
    if (!context_.monitoring()) {
        return;
    }

    common::interfaces::thread_pool_metrics metrics(thread_title_, pool_instance_id_);

    // Protect workers_ access with lock
    {
        std::scoped_lock<std::mutex> lock(workers_mutex_);
        metrics.worker_threads.value = static_cast<double>(workers_.size());
    }

    metrics.idle_threads.value = static_cast<double>(get_idle_worker_count());

    // Get pending jobs count (supports both queue_adapter_ and job_queue_)
    if (queue_adapter_) {
        metrics.jobs_pending.value = static_cast<double>(queue_adapter_->size());
    } else if (job_queue_) {
        metrics.jobs_pending.value = static_cast<double>(job_queue_->size());
    }

    // Report metrics with pool identification
    context_.update_thread_pool_metrics(thread_title_, pool_instance_id_, metrics);
}

std::size_t thread_pool::get_idle_worker_count() const {
    // Count idle workers by checking each worker's idle state
    // Thread safety: workers_mutex_ protects access to workers_ vector
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    return static_cast<std::size_t>(std::count_if(
        workers_.begin(), workers_.end(),
        [](const std::unique_ptr<thread_worker>& worker) { return worker && worker->is_idle(); }));
}

auto thread_pool::is_running() const -> bool {
    // Use acquire to ensure we see the latest pool state
    // This is important for callers making decisions based on running state
    return start_pool_.load(std::memory_order_acquire);
}

auto thread_pool::get_pending_task_count() const -> std::size_t {
    // Supports both queue_adapter_ and job_queue_
    if (queue_adapter_) {
        return queue_adapter_->size();
    }
    if (job_queue_) {
        return job_queue_->size();
    }
    return 0;
}

auto thread_pool::check_worker_health(bool restart_failed) -> std::size_t {
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    std::size_t failed_count = 0;

    // Remove dead workers using erase-remove idiom
    auto remove_iter =
        std::remove_if(workers_.begin(), workers_.end(),
                       [&failed_count](const std::unique_ptr<thread_worker>& worker) {
                           if (!worker || !worker->is_running()) {
                               ++failed_count;
                               return true;  // Remove this worker
                           }
                           return false;  // Keep this worker
                       });

    workers_.erase(remove_iter, workers_.end());

    // Restart workers if requested and pool is running
    if (restart_failed && failed_count > 0 && is_running()) {
        // Propagate diagnostics only if diagnostics() has already been initialized
        auto* diag = diagnostics_ptr_.load(std::memory_order_acquire);
        const auto sample_rate = diag ? diag->get_config().event_sample_rate : 1u;

        // Create new workers to replace failed ones
        for (std::size_t i = 0; i < failed_count; ++i) {
            // Create worker with default settings and context
            auto worker = std::make_unique<thread_worker>(false, context_);

            // Set job queue or adapter and diagnostics
            if (job_queue_) {
                worker->set_job_queue(job_queue_);
            } else if (queue_adapter_) {
                worker->set_queue_adapter(queue_adapter_);
            }
            worker->set_metrics(metrics_service_->get_basic_metrics());
            if (steal_coordinator_ != nullptr) [[unlikely]] {
                worker->set_owner_pool(this);
                configure_worker_stealing_locked(*worker);
            }
            if (diag) {
                worker->set_diagnostics(diag);
                worker->set_diagnostics_sample_rate(sample_rate);
            }

            // Start the new worker
            auto start_result = worker->start();
            if (start_result.is_err()) {
                // Failed to start, skip this worker
                continue;
            }

            workers_.push_back(std::move(worker));
        }
        sync_worker_counts_locked();
        if (steal_coordinator_ != nullptr) {
            rebuild_steal_table_locked();
        }
    } else if (failed_count > 0 && steal_coordinator_ != nullptr) {
        rebuild_steal_table_locked();
    }

    return failed_count;
}

auto thread_pool::get_active_worker_count() const -> std::size_t {
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    return static_cast<std::size_t>(std::count_if(workers_.begin(), workers_.end(),
                                                  [](const std::unique_ptr<thread_worker>& worker) {
                                                      return worker && worker->is_running();
                                                  }));
}

// ============================================================================
// Diagnostics
// ============================================================================

auto thread_pool::ensure_diagnostics() const -> diagnostics::thread_pool_diagnostics* {
    if (auto* diag = diagnostics_ptr_.load(std::memory_order_acquire)) {
        return diag;
    }

    std::scoped_lock<std::mutex> init_lock(diagnostics_init_mutex_);
    if (auto* diag = diagnostics_ptr_.load(std::memory_order_relaxed)) {
        return diag;
    }

    diagnostics_ = std::make_unique<diagnostics::thread_pool_diagnostics>(
        const_cast<thread_pool&>(*this));
    auto* diag = diagnostics_.get();

    const auto sample_rate = diag->get_config().event_sample_rate;
    {
        std::scoped_lock<std::mutex> lock(workers_mutex_);
        for (const auto& worker : workers_) {
            if (worker) {
                worker->set_diagnostics(diag);
                worker->set_diagnostics_sample_rate(sample_rate);
            }
        }
    }

    diagnostics_ptr_.store(diag, std::memory_order_release);
    return diag;
}

auto thread_pool::diagnostics() -> diagnostics::thread_pool_diagnostics& {
    return *ensure_diagnostics();
}

auto thread_pool::diagnostics() const -> const diagnostics::thread_pool_diagnostics& {
    return *ensure_diagnostics();
}

auto thread_pool::collect_worker_diagnostics() const
    -> std::vector<diagnostics::thread_info> {
    std::scoped_lock<std::mutex> lock(workers_mutex_);

    std::vector<diagnostics::thread_info> result;
    result.reserve(workers_.size());

    for (std::size_t i = 0; i < workers_.size(); ++i) {
        const auto& worker = workers_[i];
        if (!worker) {
            continue;
        }

        diagnostics::thread_info info;
        info.thread_id = worker->get_thread_id();
        info.thread_name = "Worker-" + std::to_string(i);
        info.worker_id = worker->get_worker_id();

        // Determine worker state
        if (!worker->is_running()) {
            info.state = diagnostics::worker_state::stopped;
        } else if (worker->is_idle()) {
            info.state = diagnostics::worker_state::idle;
        } else {
            info.state = diagnostics::worker_state::active;
        }

        info.state_since = worker->get_state_since();

        // Get current job info if active
        info.current_job = worker->get_current_job_info();

        // Get statistics
        info.jobs_completed = worker->get_jobs_completed();
        info.jobs_failed = worker->get_jobs_failed();
        info.total_busy_time = worker->get_total_busy_time();
        info.total_idle_time = worker->get_total_idle_time();

        // Calculate utilization
        info.update_utilization();

        result.push_back(std::move(info));
    }

    return result;
}

// ============================================================================
// Pool Policies
// ============================================================================

void thread_pool::add_policy(std::unique_ptr<pool_policy> policy) {
    if (!policy) {
        return;
    }

    worker_policy ws_config;
    std::shared_ptr<detail::work_stealing_shared_state> ws_state;
    bool is_ws_policy = false;
    if (auto* ws = dynamic_cast<work_stealing_pool_policy*>(policy.get())) {
        is_ws_policy = true;
        ws_config = ws->get_policy();
        ws_state = ws->get_shared_state();
    }

    {
        std::scoped_lock<std::mutex> lock(policies_mutex_);
        policies_.push_back(std::move(policy));
    }

    if (is_ws_policy) {
        std::scoped_lock<std::mutex> wlock(workers_mutex_);
        auto& sc = ensure_stealing_coordinator_locked();
        sc.policy = ws_config;
        sc.has_worker_policy = true;
        sc.work_stealing_state = std::move(ws_state);
        work_stealing_enabled_.store(sc.policy.enable_work_stealing, std::memory_order_release);
        for (auto& worker : workers_) {
            if (worker) {
                worker->set_owner_pool(this);
                configure_worker_stealing_locked(*worker);
            }
        }
        rebuild_steal_table_locked();
    }
}

auto thread_pool::get_policies() const -> const std::vector<std::unique_ptr<pool_policy>>& {
    return policies_;
}

auto thread_pool::remove_policy(const std::string& name) -> bool {
    bool removed_ws = false;
    bool removed = false;
    {
        std::scoped_lock<std::mutex> lock(policies_mutex_);

        auto it = std::remove_if(policies_.begin(), policies_.end(),
            [&name](const std::unique_ptr<pool_policy>& policy) {
                return policy && policy->get_name() == name;
            });

        if (it != policies_.end()) {
            policies_.erase(it, policies_.end());
            removed = true;
            removed_ws = (name == "work_stealing_pool_policy");
        }
    }

    if (removed_ws) {
        std::scoped_lock<std::mutex> wlock(workers_mutex_);
        work_stealing_enabled_.store(false, std::memory_order_release);
        if (steal_coordinator_) {
            steal_coordinator_->policy.enable_work_stealing = false;
            steal_coordinator_->work_stealing_state.reset();
            for (auto& worker : workers_) {
                if (worker) {
                    configure_worker_stealing_locked(*worker);
                }
            }
            rebuild_steal_table_locked();
        }
    }

    return removed;
}

void thread_pool::set_worker_policy(const worker_policy& policy) {
    std::scoped_lock<std::mutex> lock(workers_mutex_);
    auto& sc = ensure_stealing_coordinator_locked();
    sc.policy = policy;
    sc.has_worker_policy = true;
    work_stealing_enabled_.store(policy.enable_work_stealing, std::memory_order_release);

    if (policy.enable_work_stealing) {
        if (!sc.work_stealing_state) {
            sc.work_stealing_state = std::make_shared<detail::work_stealing_shared_state>();
        }
        sc.work_stealing_state->enabled.store(true, std::memory_order_release);
        sc.work_stealing_state->victim_selection.store(policy.victim_selection, std::memory_order_release);
    } else if (sc.work_stealing_state) {
        sc.work_stealing_state->enabled.store(false, std::memory_order_release);
    }

    for (auto& worker : workers_) {
        if (worker) {
            worker->set_owner_pool(this);
            configure_worker_stealing_locked(*worker);
        }
    }
    rebuild_steal_table_locked();
}

auto thread_pool::get_worker_policy() const -> worker_policy {
    std::scoped_lock<std::mutex> lock(workers_mutex_);
    if (!steal_coordinator_) {
        return worker_policy{};
    }
    return steal_coordinator_->policy;
}

// ============================================================================
// Internal Methods (for friend classes)
// ============================================================================

auto thread_pool::remove_workers_internal(std::size_t count, std::size_t min_workers)
    -> common::VoidResult
{
    if (count == 0) {
        return common::ok();
    }

    std::scoped_lock<std::mutex> lock(workers_mutex_);

    if (workers_.size() <= min_workers) {
        return common::error_info{
            static_cast<int>(error_code::invalid_argument),
            "Cannot remove workers: already at minimum",
            "thread_system"
        };
    }

    // Calculate how many we can actually remove
    std::size_t max_removable = workers_.size() - min_workers;
    count = std::min(count, max_removable);

    std::size_t removed = 0;

    // First pass: remove idle workers
    std::vector<std::unique_ptr<thread_worker>> removed_workers;
    auto it = workers_.begin();
    while (it != workers_.end() && removed < count) {
        if (*it && (*it)->is_idle()) {
            removed_workers.push_back(std::move(*it));
            it = workers_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }

    // If we still need to remove more, wait briefly for workers to become idle
    if (removed < count) {
        // Just return success with what we removed
        // Remaining workers will be removed on subsequent calls
        context_.log(common::interfaces::log_level::info,
            formatter::format("Removed {} of {} requested workers (remaining are busy)",
                              removed, count));
    }

    if (removed > 0) {
        sync_worker_counts_locked();
        if (steal_coordinator_ != nullptr) {
            rebuild_steal_table_locked();
        }
    }

    for (auto& removed_worker : removed_workers) {
        if (removed_worker) {
            (void)removed_worker->stop();
            (void)removed_worker->drain_local_deque();
        }
    }

    return common::ok();
}

auto thread_pool::ensure_stealing_coordinator_locked() -> stealing_coordinator& {
    if (!steal_coordinator_) {
        steal_coordinator_ = std::make_unique<stealing_coordinator>();
    }
    return *steal_coordinator_;
}

auto thread_pool::sync_worker_counts_locked() noexcept -> void {
    const std::size_t count = workers_.size();
    for (auto& worker : workers_) {
        if (worker) {
            worker->set_pool_worker_count(count);
        }
    }
}

auto thread_pool::wake_idle_worker() const noexcept -> void {
    if (queue_adapter_) {
        queue_adapter_->notify_waiter();
    } else if (job_queue_) {
        job_queue_->notify_waiter();
    }
}

KCENON_POOL_NOINLINE auto thread_pool::try_enqueue_local(std::unique_ptr<job>& job) -> bool {
    if (thread_worker::current_pool() != this) {
        return false;
    }

    auto* worker = thread_worker::current_worker();
    if (worker == nullptr || !worker->is_local_push_enabled()) {
        return false;
    }

    auto* deque = worker->get_local_deque();
    if (deque == nullptr) {
        return false;
    }

    if (queue_adapter_) {
        if (queue_adapter_->is_stopped()) {
            return false;
        }
    } else if (job_queue_ == nullptr || job_queue_->is_stopped() || job_queue_->is_bounded()) {
        return false;
    }

    metrics_service_->record_submission();

    const bool measure_latency = metrics_service_->is_enhanced_metrics_enabled();
    const auto start_time = measure_latency ? std::chrono::steady_clock::now()
                                            : std::chrono::steady_clock::time_point{};

    deque->push(job.release());
    wake_idle_worker();

    if (measure_latency) {
        const auto latency = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start_time);
        metrics_service_->record_enqueue_with_latency(latency);
        metrics_service_->record_queue_depth(deque->size());
    } else {
        metrics_service_->record_enqueue();
    }

    return true;
}

KCENON_POOL_NOINLINE auto thread_pool::try_enqueue_batch_local(
    std::vector<std::unique_ptr<job>>& jobs,
    common::VoidResult& out_result) -> bool
{
    if (thread_worker::current_pool() != this) {
        return false;
    }

    auto* worker = thread_worker::current_worker();
    if (worker == nullptr || !worker->is_local_push_enabled()) {
        return false;
    }

    auto* deque = worker->get_local_deque();
    if (deque == nullptr) {
        return false;
    }

    if (queue_adapter_) {
        if (queue_adapter_->is_stopped()) {
            return false;
        }
    } else if (job_queue_ == nullptr || job_queue_->is_stopped() || job_queue_->is_bounded()) {
        return false;
    }

    for (const auto& j : jobs) {
        if (j == nullptr) {
            out_result = common::error_info{
                static_cast<int>(error_code::invalid_argument),
                "cannot enqueue null job in batch",
                "thread_system"
            };
            return true;
        }
    }

    constexpr std::size_t kLocalBatchThreshold = 64;
    const std::size_t total = jobs.size();
    const std::size_t local_count = std::min(total, kLocalBatchThreshold);

    const bool measure_latency = metrics_service_->is_enhanced_metrics_enabled();
    const auto start_time = measure_latency ? std::chrono::steady_clock::now()
                                            : std::chrono::steady_clock::time_point{};

    metrics_service_->record_submission(local_count);
    for (std::size_t i = 0; i < local_count; ++i) {
        deque->push(jobs[i].release());
    }

    const std::size_t wake_count = std::min<std::size_t>(local_count, 8);
    for (std::size_t i = 0; i < wake_count; ++i) {
        wake_idle_worker();
    }

    if (measure_latency) {
        const auto latency = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start_time);
        metrics_service_->record_enqueue_with_latency(latency, local_count);
        metrics_service_->record_queue_depth(deque->size());
    } else {
        metrics_service_->record_enqueue(local_count);
    }

    if (total > local_count) {
        std::vector<std::unique_ptr<job>> overflow;
        overflow.reserve(total - local_count);
        for (std::size_t i = local_count; i < total; ++i) {
            overflow.push_back(std::move(jobs[i]));
        }
        const std::size_t overflow_count = overflow.size();
        metrics_service_->record_submission(overflow_count);
        auto overflow_result = queue_adapter_
            ? queue_adapter_->enqueue_batch(std::move(overflow))
            : job_queue_->enqueue_batch(std::move(overflow));
        if (overflow_result.is_err()) {
            out_result = std::move(overflow_result);
            return true;
        }
        metrics_service_->record_enqueue(overflow_count);
    }

    jobs.clear();
    out_result = common::ok();
    return true;
}

auto thread_pool::make_steal_batch_function(std::size_t self_worker_id)
    -> std::function<std::size_t(std::size_t, std::vector<job*>&, std::size_t)>
{
    struct stealer_state {
        std::shared_ptr<const steal_table_snapshot> cached_table;
        std::uint64_t cached_gen{0};
        std::uint64_t rng_state;
        std::size_t rr_cursor;
    };

    auto* coordinator = steal_coordinator_.get();
    auto state = std::make_shared<stealer_state>(stealer_state{
        nullptr,
        0,
        (static_cast<std::uint64_t>(self_worker_id) + 1ULL) * 0x9e3779b97f4a7c15ULL,
        self_worker_id
    });

    return [coordinator, state](std::size_t worker_id, std::vector<job*>& out, std::size_t max_count) -> std::size_t {
        if (max_count == 0 || coordinator == nullptr) {
            return 0;
        }

        const auto gen = coordinator->steal_table_generation.load(std::memory_order_acquire);
        if (!state->cached_table || gen != state->cached_gen) {
            std::scoped_lock<std::mutex> lock(coordinator->steal_table_mutex);
            state->cached_table = coordinator->steal_table;
            state->cached_gen = coordinator->steal_table_generation.load(std::memory_order_relaxed);
        }

        const auto& table = state->cached_table;
        if (!table || table->entries.size() <= 1) {
            return 0;
        }

        const auto& ws_state = table->state;
        if (ws_state && !ws_state->enabled.load(std::memory_order_relaxed)) {
            return 0;
        }

        const steal_policy active_policy = ws_state
            ? ws_state->victim_selection.load(std::memory_order_relaxed)
            : table->policy;

        const auto& entries = table->entries;
        const std::size_t n = entries.size();
        std::size_t stolen = 0;
        bool probed_any = false;

        auto try_victim = [&](const steal_victim_entry& victim) -> bool {
            if (victim.worker_id == worker_id || !victim.deque || victim.deque->empty()) {
                return false;
            }
            probed_any = true;
            const std::size_t got = victim.deque->steal_batch_into(out, max_count);
            if (got > 0) {
                stolen = got;
                return true;
            }
            return false;
        };

        if (active_policy == steal_policy::adaptive) {
            std::size_t best_idx = n;
            std::size_t best_size = 0;
            for (std::size_t i = 0; i < n; ++i) {
                if (entries[i].worker_id == worker_id || !entries[i].deque) {
                    continue;
                }
                const std::size_t sz = entries[i].deque->size();
                if (sz > best_size) {
                    best_size = sz;
                    best_idx = i;
                }
            }
            if (!(best_idx < n && try_victim(entries[best_idx]))) {
                const std::size_t start = state->rr_cursor++ % n;
                for (std::size_t i = 0; i < n; ++i) {
                    const std::size_t idx = (start + i) % n;
                    if (idx != best_idx && try_victim(entries[idx])) {
                        break;
                    }
                }
            }
        } else if (active_policy == steal_policy::round_robin) {
            const std::size_t start = state->rr_cursor++ % n;
            for (std::size_t i = 0; i < n; ++i) {
                if (try_victim(entries[(start + i) % n])) {
                    break;
                }
            }
        } else {
            std::uint64_t x = state->rng_state;
            x ^= x >> 12;
            x ^= x << 25;
            x ^= x >> 27;
            state->rng_state = x;
            const std::size_t start = static_cast<std::size_t>(
                (x * 0x2545F4914F6CDD1DULL) % n);
            for (std::size_t i = 0; i < n; ++i) {
                if (try_victim(entries[(start + i) % n])) {
                    break;
                }
            }
        }

        if (ws_state) {
            if (stolen > 0) {
                ws_state->successful_steals.fetch_add(1, std::memory_order_relaxed);
                ws_state->jobs_stolen.fetch_add(
                    static_cast<std::uint64_t>(stolen), std::memory_order_relaxed);
            } else if (probed_any) {
                ws_state->failed_steals.fetch_add(1, std::memory_order_relaxed);
            }
        }

        return stolen;
    };
}

auto thread_pool::configure_worker_stealing_locked(thread_worker& worker) -> void {
    auto& sc = ensure_stealing_coordinator_locked();
    if (sc.has_worker_policy) {
        worker.set_policy(sc.policy);
    }
    worker.set_work_stealing_state(sc.work_stealing_state);

    const bool stealing_on = sc.has_worker_policy
        ? sc.policy.enable_work_stealing
        : worker.get_policy().enable_work_stealing;
    if (stealing_on) {
        work_stealing_enabled_.store(true, std::memory_order_release);
        if (!worker.has_custom_steal_function()) {
            worker.set_steal_batch_function(make_steal_batch_function(worker.get_worker_id()));
        }
    } else {
        worker.set_steal_batch_function(nullptr);
    }
}

auto thread_pool::rebuild_steal_table_locked() -> void {
    if (!steal_coordinator_) {
        return;
    }

    auto& sc = *steal_coordinator_;
    if (!work_stealing_enabled_.load(std::memory_order_relaxed)) {
        std::scoped_lock<std::mutex> lock(sc.steal_table_mutex);
        if (!sc.steal_table) {
            return;
        }
        sc.steal_table.reset();
        sc.steal_table_generation.fetch_add(1, std::memory_order_release);
        return;
    }

    auto snapshot = std::make_shared<steal_table_snapshot>();
    snapshot->policy = sc.policy.victim_selection;
    snapshot->state = sc.work_stealing_state;
    snapshot->entries.reserve(workers_.size());

    for (const auto& worker : workers_) {
        if (!worker) {
            continue;
        }
        auto deque = worker->get_local_deque_shared();
        if (deque) {
            snapshot->entries.push_back(steal_victim_entry{
                worker->get_worker_id(),
                std::move(deque)
            });
        }
    }

    std::scoped_lock<std::mutex> lock(sc.steal_table_mutex);
    sc.steal_table = std::move(snapshot);
    sc.steal_table_generation.fetch_add(1, std::memory_order_release);
}

}  // namespace kcenon::thread
