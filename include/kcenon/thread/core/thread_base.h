// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file thread_base.h
 * @brief Foundational worker thread class with lifecycle management.
 *
 * Provides the base class for all worker threads in the thread system.
 * Supports both std::jthread (C++20) and std::thread with unified
 * start/stop lifecycle, periodic wake intervals, and customizable
 * work hooks (before_start, do_work, after_stop).
 *
 * @see job For the work units processed by threads
 * @see thread_worker For the specialized worker that processes job_queue
 */

#pragma once

/**
 * @defgroup core_threading Core Threading
 * @brief Foundational thread primitives including thread base and lifecycle management.
 * @{
 */
/** @} */ // end of core_threading

#include <kcenon/thread/utils/formatter.h>
#include <kcenon/thread/utils/convert_string.h>
#include "thread_conditions.h"
#include "error_handling.h"
#include "thread_impl.h"
#include "lifecycle_controller.h"

#include <mutex>
#include <memory>
#include <thread>
#include <atomic>
#include <chrono>
#include <iostream>
#include <limits>
#include <optional>
#include <condition_variable>

#ifdef USE_STD_JTHREAD
#include <stop_token>
#endif

/**
 * @namespace kcenon::thread
 * @brief Core threading foundation of the thread system library.
 *
 * The thread_module namespace provides fundamental threading primitives 
 * including the base thread class, jobs, job queues, and synchronization utilities.
 * It serves as the foundation for all thread-related functionality in the library.
 *
 * Key components include:
 * - thread_base: The fundamental worker thread class
 * - job: The base unit of work that can be scheduled and executed
 * - job_queue: A thread-safe queue for storing and retrieving jobs
 * - cancellation_token: Mechanism for cancelling ongoing operations
 *
 * This namespace implements low-level threading concepts while higher-level
 * functionality like thread pools are implemented in separate namespaces
 * that build upon these primitives.
 */
namespace kcenon::thread
{
	/**
	 * @class thread_base
	 * @brief A foundational class for implementing custom worker threads.
     * 
     * @ingroup core_threading
	 *
	 * The @c thread_base class provides a framework for managing a single worker thread,
	 * offering lifecycle methods (start, stop), optional wake intervals, and hooks
	 * (@c before_start, @c do_work, @c after_stop) for derived classes to customize behavior.
	 *
	 * This class abstracts platform-specific thread management details and provides a 
	 * unified interface for both C++20 @c std::jthread and traditional @c std::thread,
	 * selected at compile time via the @c USE_STD_JTHREAD macro.
	 *
	 * ### Key Features
	 * - Standardized thread lifecycle management (start/stop)
	 * - Thread condition monitoring
	 * - Customizable worker behavior through virtual method overrides
	 * - Optional periodic wake intervals for recurring tasks
	 * - Built-in cancellation support (via @c std::jthread or custom mechanism)
	 * - Thread-safe signaling and state management
	 *
	 * ### Thread Safety
	 * All public methods in @c thread_base are thread-safe. The class uses internal
	 * synchronization mechanisms to protect its state.
	 *
	 * ### Typical Usage
	 * 1. Inherit from @c thread_base and override @c do_work(), @c before_start(), and/or
	 *    @c after_stop() as needed.
	 * 2. Instantiate your derived class, set a wake interval if desired, then call @c start()
	 *    to launch the thread.
	 * 3. When shutting down or no longer needing the thread's work, call @c stop().
	 * 4. The thread can periodically check @c should_continue_work() or internal conditions
	 *    to determine if it should continue running.
	 *
	 * ### Example
	 * @code
	 * class my_worker : public thread_base {
	 * public:
	 *     my_worker() : thread_base("my_worker") {}
	 *
	 * protected:
	 *     common::VoidResult before_start() override {
	 *         // Initialize resources
	 *         return common::ok();
	 *     }
	 *
	 *     common::VoidResult do_work() override {
	 *         // Perform work
	 *         return common::ok();
	 *     }
	 *
	 *     common::VoidResult after_stop() override {
	 *         // Clean up resources
	 *         return common::ok();
	 *     }
	 * };
	 *
	 * int main() {
	 *     auto worker = std::make_unique<my_worker>();
	 *     worker->set_wake_interval(std::chrono::milliseconds(100)); // Wake every 100ms
	 *     auto result = worker->start();
	 *     
	 *     // Do other work...
	 *     
	 *     worker->stop();
	 *     return 0;
	 * }
	 * @endcode
	 *
	 * @see kcenon::thread::job For the work unit class processed by workers
	 * @see kcenon::thread::job_queue For the thread-safe queue used with workers
	 * @see kcenon::thread::thread_worker For a specialized worker implementation
	 */
	class thread_base
	{
	public:
		thread_base(const thread_base&) = delete;
		thread_base& operator=(const thread_base&) = delete;
		thread_base(thread_base&&) = delete;
		thread_base& operator=(thread_base&&) = delete;

		/**
		 * @brief Constructs a new @c thread_base object.
		 * @param thread_title A human-readable title for this worker thread (default:
		 * "thread_base").
		 *
		 * The @p thread_title can be useful for logging, debugging, or thread naming
		 * (where the platform supports it).
		 */
		thread_base(const std::string& thread_title = "thread_base");

		/**
		 * @brief Virtual destructor. Ensures proper cleanup of derived classes.
		 *
		 * If the thread is still running when the destructor is called, @c stop() is
		 * typically called internally to join the thread before destruction.
		 */
		virtual ~thread_base(void);

		/**
		 * @brief Sets the interval at which the worker thread should wake up (if any).
		 * @param wake_interval Duration in milliseconds for periodic wake-ups, or @c std::nullopt
		 *                      to disable periodic wake-ups.
		 *
		 * If a wake interval is set, the worker thread can periodically perform some action (e.g.,
		 * housekeeping tasks) even if there's no immediate external signal.
		 * 
		 * @note This method is thread-safe.
		 */
		auto set_wake_interval(const std::optional<std::chrono::milliseconds>& wake_interval)
			-> void;

		/**
		 * @brief Gets the current wake interval setting.
		 * @return The wake interval if set, or @c std::nullopt if periodic wake-ups are disabled.
		 * 
		 * @note This method is thread-safe.
		 */
		[[nodiscard]] auto get_wake_interval() const 
			-> std::optional<std::chrono::milliseconds>;

		/**
		 * @brief Starts the worker thread.
		 * @return @c common::VoidResult containing an error on failure, or success value if successful.
		 *
		 * Internally, this method:
		 * 1. Calls @c before_start() to allow derived classes to perform setup.
		 * 2. Spawns a new thread (using either @c std::jthread or @c std::thread).
		 * 3. Repeatedly calls @c do_work() until the thread is signaled to stop.
		 */
		auto start(void) -> common::VoidResult;

		/**
		 * @brief Requests the worker thread to stop and waits for it to finish.
		 * @return @c common::VoidResult containing an error on failure, or success value if successful.
		 *
		 * Internally, this method:
		 * 1. Signals the thread to stop (via @c stop_source_ or @c stop_requested_).
		 * 2. Joins the thread, ensuring it has fully exited.
		 * 3. Calls @c after_stop() for post-shutdown cleanup in derived classes.
		 *
		 * @note The caller must release any locks the worker needs to finish,
		 * since this operation synchronously joins the worker.
		 */
		auto stop(void) -> common::VoidResult;

		/**
		 * @brief Returns the worker thread's title.
		 * @return A string representing the thread's title.
		 */
		[[nodiscard]] auto get_thread_title() const -> std::string { return thread_title_; }

		/**
		 * @brief Checks whether the worker thread is currently running.
		 * @return @c true if the thread is running, @c false otherwise.
		 *
		 * This depends on the thread's internal condition state (e.g., @c
		 * thread_conditions::running).
		 */
		[[nodiscard]] auto is_running() const -> bool;

		/**
		 * @brief Gets the native thread ID of the worker thread.
		 * @return The std::thread::id of the worker thread, or default-constructed
		 *         id if the thread is not running.
		 *
		 * Thread Safety:
		 * - Safe to call from any thread
		 * - Returns valid ID only when thread is running
		 */
		[[nodiscard]] auto get_thread_id() const -> std::thread::id;

		/**
		 * @brief Returns a string representation of this @c thread_base object.
		 * @return A string containing descriptive or diagnostic information about the thread.
		 *
		 * Derived classes may override this to include additional details (e.g., current status,
		 * counters, or other state).
		 */
		[[nodiscard]] virtual auto to_string(void) const -> std::string;

	protected:
		/**
		 * @brief Determines whether the thread should continue doing work.
		 * @return @c true if there is work to do, @c false otherwise.
		 *
		 * The default implementation always returns @c false (indicating no ongoing work).
		 * Override this in derived classes if you wish the thread to perform repeated tasks
		 * until some condition changes.
		 */
		[[nodiscard]] virtual auto should_continue_work(void) const -> bool { return false; }

		/**
		 * @brief Checks whether a stop has been requested on this thread.
		 * @return @c true if stop has been requested via stop().
		 */
		[[nodiscard]] auto is_stop_requested(void) const noexcept -> bool
		{
			return lifecycle_.is_stop_requested();
		}

		/**
		 * @brief Called just before the worker thread starts running.
		 * @return @c common::VoidResult containing an error on failure, or success value if successful.
		 *
		 * Override this method in derived classes to perform any initialization or setup
		 * required before the worker thread begins its main loop.
		 */
		virtual auto before_start(void) -> common::VoidResult { return common::ok(); }

		/**
		 * @brief The main work routine for the worker thread.
		 * @return @c common::VoidResult containing an error on failure, or success value if successful.
		 *
		 * Derived classes should override this method to implement the actual work the thread
		 * needs to perform. This method is called repeatedly (in an internal loop) until the
		 * thread is signaled to stop or @c should_continue_work() returns @c false.
		 * It executes without the lifecycle mutex held.
		 */
		virtual auto do_work(void) -> common::VoidResult { return common::ok(); }

		/**
		 * @brief Called immediately after the worker thread has stopped.
		 * @return @c common::VoidResult containing an error on failure, or success value if successful.
		 *
		 * Override this method in derived classes to perform any cleanup or finalization tasks
		 * once the worker thread has fully exited.
		 */
		virtual auto after_stop(void) -> common::VoidResult { return common::ok(); }

		/**
		 * @brief Called when stop() is requested, before the thread actually stops.
		 *
		 * This hook allows derived classes to perform cancellation-related operations,
		 * such as signaling running jobs to cancel. This is called from the thread
		 * requesting the stop (not from the worker thread itself).
		 *
		 * The default implementation does nothing. Override this to propagate
		 * cancellation signals to any active work items.
		 *
		 * Thread Safety:
		 * - Called from the thread calling stop()
		 * - May be called concurrently with do_work()
		 * - Implementations must be thread-safe
		 *
		 * @note This is called after the stop flag is set but before joining the thread
		 */
		virtual auto on_stop_requested(void) -> void {}

	protected:
		/**
		 * @brief Sentinel representation meaning no wake interval is configured.
		 */
		static constexpr std::chrono::milliseconds::rep no_wake_interval_rep =
			std::numeric_limits<std::chrono::milliseconds::rep>::min();

		/**
		 * @brief Atomic millisecond count for periodic thread wake-ups.
		 *
		 * Equal to @c no_wake_interval_rep when periodic wake-ups are disabled.
		 */
		std::atomic<std::chrono::milliseconds::rep> wake_interval_rep_{no_wake_interval_rep};

	private:
		/**
		 * @brief Counter for consecutive failures in do_work() execution.
		 *
		 * This counter is incremented each time do_work() throws an exception.
		 * It is reset to 0 when do_work() completes successfully.
		 * Used to implement exponential backoff and prevent infinite error loops.
		 */
		std::atomic<int> consecutive_failures_{0};

		/**
		 * @brief Maximum number of consecutive failures before stopping the thread.
		 *
		 * If do_work() throws exceptions this many times in a row, the thread
		 * will stop automatically to prevent infinite error loops and resource exhaustion.
		 */
		static constexpr int max_consecutive_failures = 10;

		/**
		 * @brief Lifecycle controller managing thread state and synchronization.
		 *
		 * Consolidates condition variable, mutex, stop request, and state management
		 * into a single reusable component.
		 */
		lifecycle_controller lifecycle_;

#ifdef USE_STD_JTHREAD
		/**
		 * @brief A @c std::jthread (if available) for managing the worker thread's lifecycle.
		 *
		 * When using jthread, stopping is signaled via lifecycle_controller.
		 */
		std::unique_ptr<std::jthread> worker_thread_;
#else
		/**
		 * @brief A @c std::thread for managing the worker thread's lifecycle (legacy mode).
		 *
		 * If @c USE_STD_JTHREAD is not defined, we fall back to a standard thread.
		 */
		std::unique_ptr<std::thread> worker_thread_;
#endif

		/**
		 * @brief A string title for identifying or naming the worker thread.
		 */
		std::string thread_title_;
	};
} // namespace kcenon::thread

// ----------------------------------------------------------------------------
// Formatter specializations for thread_base
// ----------------------------------------------------------------------------

#include <kcenon/thread/utils/formatter_macros.h>

// Generate formatter specializations for kcenon::thread::thread_base
DECLARE_FORMATTER(kcenon::thread::thread_base)
