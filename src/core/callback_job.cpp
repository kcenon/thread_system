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
	namespace
	{
		using simple_fn = std::function<common::VoidResult(void)>;
		using data_fn = std::function<common::VoidResult(const std::vector<uint8_t>&)>;

		template <typename LegacyFn>
		auto make_simple_variant(LegacyFn&& cb) -> simple_fn
		{
			if (!cb)
			{
				return {};
			}
			return [fn = std::forward<LegacyFn>(cb)]() -> common::VoidResult {
				auto result = fn();
				if (result.has_value())
				{
					return common::error_info{
						static_cast<int>(error_code::job_execution_failed),
						std::move(result.value()),
						"thread_system"
					};
				}
				return common::ok();
			};
		}

		template <typename LegacyDataFn>
		auto make_data_variant(LegacyDataFn&& cb) -> data_fn
		{
			if (!cb)
			{
				return {};
			}
			return [fn = std::forward<LegacyDataFn>(cb)](const std::vector<uint8_t>& callback_data)
				-> common::VoidResult {
				auto result = fn(callback_data);
				if (result.has_value())
				{
					return common::error_info{
						static_cast<int>(error_code::job_execution_failed),
						std::move(result.value()),
						"thread_system"
					};
				}
				return common::ok();
			};
		}
	} // namespace

	callback_job::callback_job(const std::function<std::optional<std::string>(void)>& callback,
							   const std::string& name)
		: job(name)
		, callback_storage_(make_simple_variant(callback))
	{
	}

	callback_job::callback_job(std::function<std::optional<std::string>(void)>&& callback,
							   const std::string& name)
		: job(name)
		, callback_storage_(make_simple_variant(std::move(callback)))
	{
	}

	callback_job::callback_job(
		const std::function<common::VoidResult(void)>& callback,
		const std::string& name)
		: job(name)
		, callback_storage_(std::in_place_type<simple_callback_type>, callback)
	{
	}

	callback_job::callback_job(
		std::function<common::VoidResult(void)>&& callback,
		const std::string& name)
		: job(name)
		, callback_storage_(std::in_place_type<simple_callback_type>, std::move(callback))
	{
	}

	callback_job::callback_job(
		const std::function<std::optional<std::string>(const std::vector<uint8_t>&)>& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name)
		, callback_storage_(make_data_variant(data_callback))
	{
	}

	callback_job::callback_job(
		std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name)
		, callback_storage_(make_data_variant(std::move(data_callback)))
	{
	}

	callback_job::callback_job(
		std::function<std::optional<std::string>(const std::vector<uint8_t>&)>&& data_callback,
		std::vector<uint8_t>&& data, const std::string& name)
		: job(std::move(data), name)
		, callback_storage_(make_data_variant(std::move(data_callback)))
	{
	}

	callback_job::callback_job(
		const std::function<common::VoidResult(const std::vector<uint8_t>&)>& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name)
		, callback_storage_(std::in_place_type<data_callback_type>, data_callback)
	{
	}

	callback_job::callback_job(
		std::function<common::VoidResult(const std::vector<uint8_t>&)>&& data_callback,
		const std::vector<uint8_t>& data, const std::string& name)
		: job(data, name)
		, callback_storage_(std::in_place_type<data_callback_type>, std::move(data_callback))
	{
	}

	callback_job::callback_job(
		std::function<common::VoidResult(const std::vector<uint8_t>&)>&& data_callback,
		std::vector<uint8_t>&& data, const std::string& name)
		: job(std::move(data), name)
		, callback_storage_(std::in_place_type<data_callback_type>, std::move(data_callback))
	{
	}

	callback_job::~callback_job(void) {}

	auto callback_job::do_work(void) -> common::VoidResult
	{
		if (auto* data_cb = std::get_if<data_callback_type>(&callback_storage_))
		{
			if (*data_cb)
			{
				return (*data_cb)(data_);
			}
		}
		else if (auto* cb = std::get_if<simple_callback_type>(&callback_storage_))
		{
			if (*cb)
			{
				return (*cb)();
			}
		}
		return job::do_work();
	}
} // namespace kcenon::thread