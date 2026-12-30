// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file callback_job.h
 * @brief Specialized job class that encapsulates user-defined callbacks.
 *
 * @see job For the base job class
 * @see job_builder For fluent job construction
 */

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include "job.h"
#include "job_slab_allocator.h"

namespace kcenon::thread
{
	/**
	 * @class callback_job
	 * @brief A specialized job class that encapsulates user-defined callbacks.
	 *
	 * The @c callback_job class provides two main mechanisms for defining job behavior:
	 * - A callback that takes no parameters (@c callback_), for general-purpose tasks.
	 * - A callback that takes a @c std::vector<uint8_t> as a parameter (@c data_callback_),
	 *   allowing you to pass raw data to the job when it is constructed.
	 *
	 * Callbacks return @c common::VoidResult for success/error indication.
	 * Legacy callbacks returning @c std::optional<std::string> are also supported
	 * and automatically converted.
	 *
	 * @note For more advanced job composition (cancellation, retry, etc.),
	 * consider using @c job_builder instead.
	 *
	 * @see job_builder
	 */
	class callback_job : public job
	{
	public:
		/**
		 * @brief Constructs a new @c callback_job instance with a parameterless callback.
		 *
		 * Use this constructor if your job logic does not require any input data.
		 *
		 * @param callback A function object that performs the job's work.
		 *                 - Returns @c std::nullopt on success.
		 *                 - Returns a @c std::string on failure.
		 * @param name     An optional name for this job (default is "callback_job").
		 *
		 * Example:
		 * @code
		 * callback_job(
		 *     []() {
		 *         // Job logic...
		 *         return std::nullopt; // or std::string("Error message");
		 *     },
		 *     "my_named_job"
		 * );
		 * @endcode
		 */
		callback_job(const std::function<std::optional<std::string>(void)>& callback,
					 const std::string& name = "callback_job");

		/**
		 * @brief Constructs a new @c callback_job by moving a legacy parameterless callback.
		 */
		callback_job(std::function<std::optional<std::string>(void)>&& callback,
					 const std::string& name = "callback_job");

		/**
		 * @brief Constructs a new @c callback_job instance with a parameterless callback using modern error handling.
		 *
		 * @param callback A function object that performs the job's work.
		 *                 - Returns @c common::VoidResult on success or failure.
		 * @param name     An optional name for this job (default is "callback_job").
		 */
		callback_job(const std::function<common::VoidResult(void)>& callback,
					 const std::string& name = "callback_job");

		/**
		 * @brief Constructs a new @c callback_job by moving a modern parameterless callback.
		 */
		callback_job(std::function<common::VoidResult(void)>&& callback,
					 const std::string& name = "callback_job");

		/**
		 * @brief Constructs a new @c callback_job instance with a data-based callback.
		 *
		 * Use this constructor if your job logic requires raw byte data to process.
		 *
		 * @param data_callback A function object that performs the job's work, taking a
		 *                      @c std::vector<uint8_t> as its input.
		 *                      - Returns @c std::nullopt on success.
		 *                      - Returns a @c std::string on failure.
		 * @param data          A vector of bytes that will be passed to @p data_callback
		 *                      when the job is executed.
		 * @param name          An optional name for this job (default is "data_callback_job").
		 *
		 * Example:
		 * @code
		 * std::vector<uint8_t> payload = {0x01, 0x02, 0x03};
		 *
		 * // A job that processes the 'payload'
		 * callback_job(
		 *     [](const std::vector<uint8_t>& data) -> std::optional<std::string> {
		 *         if (data.empty()) {
		 *             return std::string{"No data provided"};
		 *         }
		 *         // Process 'data' here...
		 *         return std::nullopt; // success
		 *     },
		 *     payload,
		 *     "my_data_job"
		 * );
		 * @endcode
		 */
		callback_job(const std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&
						 data_callback,
					 const std::vector<uint8_t>& data,
					 const std::string& name = "data_callback_job");

		/**
		 * @brief Constructs a new @c callback_job by moving a legacy data-based callback.
		 */
		callback_job(std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&&
						 data_callback,
					 const std::vector<uint8_t>& data,
					 const std::string& name = "data_callback_job");

		/**
		 * @brief Constructs a new @c callback_job by moving a legacy data-based callback and data.
		 */
		callback_job(std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&&
						 data_callback,
					 std::vector<uint8_t>&& data,
					 const std::string& name = "data_callback_job");

		/**
		 * @brief Constructs a new @c callback_job instance with a data-based callback using modern error handling.
		 *
		 * @param data_callback A function object that performs the job's work, taking a
		 *                      @c std::vector<uint8_t> as its input.
		 *                      - Returns @c common::VoidResult on success or failure.
		 * @param data          A vector of bytes that will be passed to @p data_callback
		 *                      when the job is executed.
		 * @param name          An optional name for this job (default is "data_callback_job").
		 */
		callback_job(const std::function<common::VoidResult(const std::vector<uint8_t>&)>&
						 data_callback,
					 const std::vector<uint8_t>& data,
					 const std::string& name = "data_callback_job");

		/**
		 * @brief Constructs a new @c callback_job by moving a modern data-based callback.
		 */
		callback_job(std::function<common::VoidResult(const std::vector<uint8_t>&)>&&
						 data_callback,
					 const std::vector<uint8_t>& data,
					 const std::string& name = "data_callback_job");

		/**
		 * @brief Constructs a new @c callback_job by moving a modern data-based callback and data.
		 */
		callback_job(std::function<common::VoidResult(const std::vector<uint8_t>&)>&&
						 data_callback,
					 std::vector<uint8_t>&& data,
					 const std::string& name = "data_callback_job");

		callback_job(const callback_job&) = delete;
		auto operator=(const callback_job&) -> callback_job& = delete;
		callback_job(callback_job&&) noexcept = default;
		auto operator=(callback_job&&) noexcept -> callback_job& = default;

		/**
		 * @brief Virtual destructor for proper cleanup in derived classes.
		 */
		~callback_job(void) override;

		KCENON_THREAD_DEFINE_SLAB_OPERATORS()

		/**
		 * @brief Executes the appropriate callback function to perform the job's work.
		 *
		 * @return @c std::optional<std::string>
		 *         - @c std::nullopt if the job completes successfully.
		 *         - A non-empty @c std::string indicating an error message if the job fails.
		 *
		 * This method is typically called by a job-processing mechanism (e.g., a thread pool)
		 * rather than directly by user code. However, manual invocation is possible if desired.
		 *
		 * The logic internally checks which callback has been provided:
		 * - If @c data_callback_ is set, @c do_work() invokes it with the associated data.
		 * - Otherwise, it invokes the parameterless @c callback_.
		 */
		[[nodiscard]] auto do_work(void) -> common::VoidResult override;

	protected:
		using simple_callback_type = std::function<common::VoidResult(void)>;
		using data_callback_type = std::function<common::VoidResult(const std::vector<uint8_t>&)>;

		/**
		 * @brief Discriminated storage holding at most one callback variant
		 *        instead of two separate std::function slots.
		 */
		std::variant<std::monostate, simple_callback_type, data_callback_type> callback_storage_;
	};

	/**
	 * @class inline_callable_job
	 * @brief Zero-type-erasure job storing a concrete callable inline.
	 *
	 * Eliminates std::function wrapper allocations and supports move-only and
	 * large-capture callables inside a single job heap allocation.
	 */
	template <typename Callable>
	class inline_callable_job final : public job
	{
	public:
		static_assert(std::is_invocable_v<Callable&>,
		              "inline_callable_job callable must be invocable with no arguments");

		KCENON_THREAD_DEFINE_FINAL_SLAB_OPERATORS(inline_callable_job)

		template <typename Fn>
		explicit inline_callable_job(Fn&& fn, const std::string& name = "callable_job")
			: job(name)
			, callable_(std::forward<Fn>(fn))
		{
		}

		[[nodiscard]] auto do_work(void) -> common::VoidResult override
		{
			using result_t = std::invoke_result_t<Callable&>;
			if constexpr (std::is_void_v<result_t>)
			{
				callable_();
				return common::ok();
			}
			else if constexpr (std::is_same_v<std::decay_t<result_t>, common::VoidResult>)
			{
				return callable_();
			}
			else if constexpr (std::is_convertible_v<result_t, std::optional<std::string>>)
			{
				std::optional<std::string> res = callable_();
				if (res.has_value())
				{
					return common::error_info{
						static_cast<int>(error_code::job_execution_failed),
						std::move(*res),
						"thread_system"
					};
				}
				return common::ok();
			}
			else
			{
				(void)callable_();
				return common::ok();
			}
		}

	private:
		Callable callable_;
	};

	/**
	 * @brief Factory constructing a single-allocation job wrapping any callable.
	 */
	template <typename Fn>
	[[nodiscard]] inline auto make_callable_job(Fn&& fn, const std::string& name = "callable_job")
		-> std::unique_ptr<job>
	{
		return std::make_unique<inline_callable_job<std::decay_t<Fn>>>(
			std::forward<Fn>(fn), name);
	}
} // namespace kcenon::thread
