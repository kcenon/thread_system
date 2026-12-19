// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/callback_job.h>

/**
 * @file callback_job.cpp
 * @brief Implementation of callback-based job execution for the thread system.
 *
 * This file contains the implementation of the callback_job class, which provides
 * a flexible way to create jobs using lambda functions, function objects, or 
 * plain function pointers. The callback_job class supports multiple callback
 * types for different use cases and automatic error handling conversion.
 * 
 * Key Features:
 * - Multiple callback types (parameterless, data-based)
 * - Automatic error conversion from legacy to modern error handling
 * - Type-safe callback storage and execution
 * - Support for both lambda functions and function objects
 * - Efficient data handling for data-based callbacks
 */

namespace kcenon::thread
{
	/**
	 * @brief Constructs a callback job with legacy error-returning callback.
	 * 
	 * Implementation details:
	 * - Adapts legacy std::optional<std::string> error format to modern result_void
	 * - Wraps the provided callback in a lambda that performs error conversion
	 * - Sets data_callback_ to nullptr since this is not a data-based callback
	 * - Inherits job name from base job class for identification
	 * 
	 * Error Conversion:
	 * - std::nullopt (no error) -> successful result_void
	 * - std::string (error message) -> error with job_execution_failed code
	 * 
	 * Performance Considerations:
	 * - Single lambda capture by value (efficient for small callbacks)
	 * - No dynamic allocation for callback storage
	 * - Minimal overhead during execution
	 * 
	 * @param callback Legacy callback function returning optional error string
	 * @param name Descriptive name for this job (for debugging/logging)
	 */
	callback_job::callback_job(const std::function<std::optional<std::string>(void)>& callback,
							   const std::string& name)
		: job(name), callback_([callback](void) -> common::VoidResult {
			// Call the original callback and convert error format
			auto result = callback();
			if (result.has_value()) {
				// Error occurred: convert string to error object
				return common::error_info{static_cast<int>(error_code::job_execution_failed), result.value(), "thread_system"};
			}
			// Success: return empty result
			return common::ok();
		}), data_callback_(nullptr)
	{
	}

	callback_job::callback_job(std::function<std::optional<std::string>(void)>&& callback,
							   const std::string& name)
		: job(name), callback_([cb = std::move(callback)](void) -> common::VoidResult {
			auto result = cb();
			if (result.has_value()) {
				return common::error_info{static_cast<int>(error_code::job_execution_failed), result.value(), "thread_system"};
			}
			return common::ok();
		}), data_callback_(nullptr)
	{
	}

	/**
	 * @brief Constructs a callback job with modern result_void-returning callback.
	 * 
	 * Implementation details:
	 * - Direct storage of modern callback without error conversion
	 * - More efficient than legacy version (no wrapper lambda)
	 * - Sets data_callback_ to nullptr since this is not a data-based callback
	 * - Preferred constructor for new code due to better error handling
	 * 
	 * Modern Error Handling:
	 * - Uses result_void type with rich error information
	 * - Supports error codes and detailed error messages
	 * - Better composability with other result-based APIs
	 * 
	 * @param callback Modern callback function returning result_void
	 * @param name Descriptive name for this job (for debugging/logging)
	 */
	callback_job::callback_job(
		const std::function<common::VoidResult(void)>& callback,
		const std::string& name)
		: job(name), callback_(callback), data_callback_(nullptr)
	{
	}

	callback_job::callback_job(
		std::function<common::VoidResult(void)>&& callback,
		const std::string& name)
		: job(name), callback_(std::move(callback)), data_callback_(nullptr)
	{
	}

	/**
	 * @brief Constructs a data-based callback job with legacy error handling.
	 * 
	 * Implementation details:
	 * - Stores binary data in base job class for later processing
	 * - Adapts legacy data callback to modern error handling
	 * - Sets regular callback_ to nullptr since this uses data processing
	 * - Wraps data callback in lambda for error format conversion
	 * 
	 * Data Processing:
	 * - Binary data is passed to callback during execution
	 * - Useful for jobs that need to process files, network data, etc.
	 * - Data is stored efficiently in the job object
	 * 
	 * Error Conversion:
	 * - Same conversion logic as parameterless legacy callback
	 * - Maintains backward compatibility with existing code
	 * 
	 * @param data_callback Legacy data-processing callback
	 * @param data Binary data to be processed by the callback
	 * @param name Descriptive name for this job
	 */
	callback_job::callback_job(
		const std::function<std::optional<std::string>(const std::vector<uint8_t>&)>& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name), callback_(nullptr), data_callback_([data_callback](const std::vector<uint8_t>& callback_data) -> common::VoidResult {
			// Call the original data callback with provided data
			auto result = data_callback(callback_data);
			if (result.has_value()) {
				// Error occurred: convert string to error object
				return common::error_info{static_cast<int>(error_code::job_execution_failed), result.value(), "thread_system"};
			}
			// Success: return empty result
			return common::ok();
		})
	{
	}

	callback_job::callback_job(
		std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name), callback_(nullptr), data_callback_([cb = std::move(data_callback)](const std::vector<uint8_t>& callback_data) -> common::VoidResult {
			auto result = cb(callback_data);
			if (result.has_value()) {
				return common::error_info{static_cast<int>(error_code::job_execution_failed), result.value(), "thread_system"};
			}
			return common::ok();
		})
	{
	}

	callback_job::callback_job(
		std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&& data_callback,
		std::vector<uint8_t>&& data, const std::string& name)
		: job(std::move(data), name), callback_(nullptr), data_callback_([cb = std::move(data_callback)](const std::vector<uint8_t>& callback_data) -> common::VoidResult {
			auto result = cb(callback_data);
			if (result.has_value()) {
				return common::error_info{static_cast<int>(error_code::job_execution_failed), result.value(), "thread_system"};
			}
			return common::ok();
		})
	{
	}

	/**
	 * @brief Constructs a data-based callback job with modern error handling.
	 * 
	 * Implementation details:
	 * - Direct storage of modern data callback without conversion
	 * - Most efficient option for data-processing jobs
	 * - Sets regular callback_ to nullptr since this uses data processing
	 * - Preferred constructor for new data-processing code
	 * 
	 * Data Handling:
	 * - Efficiently stores data in base job class
	 * - Data is passed by const reference during execution
	 * - Supports large data sets without excessive copying
	 * 
	 * @param data_callback Modern data-processing callback
	 * @param data Binary data to be processed by the callback
	 * @param name Descriptive name for this job
	 */
	callback_job::callback_job(
		const std::function<common::VoidResult(const std::vector<uint8_t>&)>& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name), callback_(nullptr), data_callback_(data_callback)
	{
	}

	callback_job::callback_job(
		std::function<common::VoidResult(const std::vector<uint8_t>&)>&& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name), callback_(nullptr), data_callback_(std::move(data_callback))
	{
	}

	callback_job::callback_job(
		std::function<common::VoidResult(const std::vector<uint8_t>&)>&& data_callback,
		std::vector<uint8_t>&& data, const std::string& name)
		: job(std::move(data), name), callback_(nullptr), data_callback_(std::move(data_callback))
	{
	}

	/**
	 * @brief Destroys the callback job.
	 * 
	 * Implementation details:
	 * - std::function destructors handle callback cleanup automatically
	 * - No manual cleanup required due to RAII design
	 * - Base job destructor handles data cleanup if present
	 */
	callback_job::~callback_job(void) {}

	/**
	 * @brief Executes the callback job by calling the appropriate callback function.
	 * 
	 * Implementation details:
	 * - Uses priority-based callback selection for optimal performance
	 * - Data callbacks take precedence over regular callbacks
	 * - Falls back to base class implementation if no callbacks are set
	 * - Provides consistent error handling across all callback types
	 * 
	 * Execution Priority:
	 * 1. Data callback (if data_callback_ is set)
	 * 2. Regular callback (if callback_ is set)
	 * 3. Base class do_work() (fallback for empty job)
	 * 
	 * Performance Considerations:
	 * - Minimal overhead for callback selection (simple pointer checks)
	 * - Direct function call without additional abstraction layers
	 * - No dynamic dispatch - compile-time type safety
	 * 
	 * Error Propagation:
	 * - Errors from callbacks are passed through unchanged
	 * - Modern callbacks return result_void directly
	 * - Legacy callbacks have errors converted automatically
	 * 
	 * @return Result of callback execution or base class implementation
	 */
	auto callback_job::do_work(void) -> common::VoidResult
	{
		// Priority 1: Data callback with stored binary data
		if (data_callback_)
		{
			// Execute data-processing callback with job's stored data
			return data_callback_(data_);
		}
		// Priority 2: Standard parameterless callback
		else if (callback_)
		{
			// Execute standard callback function
			return callback_();
		}
		// Priority 3: Fallback to base class implementation
		else
		{
			// No callbacks set - delegate to base job class
			// This typically returns a "not implemented" error
			return job::do_work();
		}
	}
} // namespace kcenon::thread