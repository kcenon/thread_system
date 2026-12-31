// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/thread_pool_builder.h>
#include <kcenon/thread/adapters/adaptive_queue_adapter.h>
#include <kcenon/thread/adapters/lockfree_queue_adapter.h>
#include <kcenon/thread/utils/formatter.h>

namespace kcenon::thread
{
	thread_pool_builder::thread_pool_builder(const std::string& name)
		: name_(name)
		, worker_count_(0)
		, context_()
		, enable_diagnostics_(false)
		, enable_enhanced_metrics_(false)
	{
	}

	thread_pool_builder& thread_pool_builder::with_workers(std::size_t count)
	{
		worker_count_ = count;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_context(const thread_context& context)
	{
		context_ = context;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_queue(std::shared_ptr<job_queue> queue)
	{
		custom_queue_ = std::move(queue);
		queue_adapter_.reset();
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_queue_adapter(
		std::unique_ptr<pool_queue_adapter_interface> adapter)
	{
		queue_adapter_ = std::move(adapter);
		custom_queue_.reset();
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_adaptive_queue(
		adaptive_job_queue::policy policy)
	{
		queue_adapter_ = make_adaptive_queue_adapter(policy);
		custom_queue_.reset();
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_lockfree_queue()
	{
		queue_adapter_ = make_lockfree_queue_adapter();
		custom_queue_.reset();
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_circuit_breaker(
		const circuit_breaker_config& config)
	{
		circuit_breaker_config_ = config;
		shared_circuit_breaker_.reset();
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_circuit_breaker(
		std::shared_ptr<circuit_breaker> cb)
	{
		shared_circuit_breaker_ = std::move(cb);
		circuit_breaker_config_.reset();
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_autoscaling(
		const autoscaling_policy& config)
	{
		autoscaling_config_ = config;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_work_stealing()
	{
		worker_policy config;
		config.enable_work_stealing = true;
		work_stealing_config_ = config;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_work_stealing(const worker_policy& config)
	{
		work_stealing_config_ = config;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_diagnostics()
	{
		enable_diagnostics_ = true;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_enhanced_metrics()
	{
		enable_enhanced_metrics_ = true;
		return *this;
	}

	thread_pool_builder& thread_pool_builder::with_policy(std::unique_ptr<pool_policy> policy)
	{
		policies_.push_back(std::move(policy));
		return *this;
	}

	std::shared_ptr<thread_pool> thread_pool_builder::build()
	{
		std::shared_ptr<thread_pool> pool;

		if (queue_adapter_)
		{
			pool = std::make_shared<thread_pool>(name_, std::move(queue_adapter_), context_);
		}
		else if (custom_queue_)
		{
			pool = std::make_shared<thread_pool>(name_, custom_queue_, context_);
		}
		else
		{
			pool = std::make_shared<thread_pool>(name_, context_);
		}

		std::size_t worker_count = worker_count_;
		if (worker_count == 0)
		{
			worker_count = std::thread::hardware_concurrency();
			if (worker_count == 0)
			{
				worker_count = 4;
			}
		}

		for (std::size_t i = 0; i < worker_count; ++i)
		{
			auto worker = std::make_unique<thread_worker>(false, context_);
			auto enqueue_result = pool->enqueue(std::move(worker));
			if (enqueue_result.is_err())
			{
				context_.log(
					common::interfaces::log_level::error,
					utility_module::formatter::format(
						"Failed to add worker {} to pool '{}': {}",
						i,
						name_,
						enqueue_result.error().message));
				reset();
				return nullptr;
			}
		}

		if (circuit_breaker_config_.has_value())
		{
			auto cb_policy = std::make_unique<circuit_breaker_policy>(
				circuit_breaker_config_.value());
			pool->add_policy(std::move(cb_policy));
		}
		else if (shared_circuit_breaker_)
		{
			auto cb_policy = std::make_unique<circuit_breaker_policy>(
				shared_circuit_breaker_);
			pool->add_policy(std::move(cb_policy));
		}

		if (autoscaling_config_.has_value())
		{
			auto as_policy = std::make_unique<autoscaling_pool_policy>(
				*pool, autoscaling_config_.value());
			pool->add_policy(std::move(as_policy));
		}

		if (work_stealing_config_.has_value())
		{
			auto ws_policy = std::make_unique<work_stealing_pool_policy>(
				work_stealing_config_.value());
			pool->add_policy(std::move(ws_policy));
		}

		for (auto& policy : policies_)
		{
			pool->add_policy(std::move(policy));
		}

		if (enable_enhanced_metrics_)
		{
			pool->set_enhanced_metrics_enabled(true);
		}

		if (enable_diagnostics_)
		{
			(void)pool->diagnostics();
		}

		reset();

		return pool;
	}

	std::shared_ptr<thread_pool> thread_pool_builder::build_and_start()
	{
		auto pool = build();
		if (pool)
		{
			(void)pool->start();
		}
		return pool;
	}

	void thread_pool_builder::reset()
	{
		name_ = "thread_pool";
		worker_count_ = 0;
		context_ = thread_context();
		custom_queue_.reset();
		queue_adapter_.reset();
		policies_.clear();
		enable_diagnostics_ = false;
		enable_enhanced_metrics_ = false;
		circuit_breaker_config_.reset();
		shared_circuit_breaker_.reset();
		autoscaling_config_.reset();
		work_stealing_config_.reset();
	}

} // namespace kcenon::thread
