// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/impl/typed_pool/aging_typed_job_queue.h>
#include <kcenon/thread/core/error_handling.h>

#include <cmath>
#include <algorithm>

namespace kcenon::thread
{
	template <typename job_type>
	aging_typed_job_queue_t<job_type>::aging_typed_job_queue_t(priority_aging_config config)
		: config_(std::move(config))
		, stats_start_time_(std::chrono::steady_clock::now())
	{
		if constexpr (kUseFixedQueues)
		{
			for (auto& q : fast_queues_)
			{
				q = std::make_unique<queue_type>();
			}
		}
	}

	template <typename job_type>
	aging_typed_job_queue_t<job_type>::~aging_typed_job_queue_t()
	{
		stop_aging();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::start_aging() -> void
	{
		if (aging_running_.exchange(true))
		{
			return; // Already running
		}

		aging_thread_ = std::make_unique<std::thread>([this]() {
			aging_loop();
		});
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::stop_aging() -> void
	{
		if (!aging_running_.exchange(false))
		{
			return; // Not running
		}

		{
			std::lock_guard lock(aging_mutex_);
			aging_cv_.notify_all();
		}

		if (aging_thread_ && aging_thread_->joinable())
		{
			aging_thread_->join();
		}
		aging_thread_.reset();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::is_aging_running() const -> bool
	{
		return aging_running_.load();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::aging_loop() -> void
	{
		while (aging_running_.load())
		{
			{
				std::unique_lock lock(aging_mutex_);
				aging_cv_.wait_for(lock, config_.aging_interval, [this]() {
					return !aging_running_.load();
				});
			}

			if (!aging_running_.load())
			{
				break;
			}

			if (config_.enabled)
			{
				apply_aging();
				check_starvation();
			}
		}
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::apply_aging() -> std::size_t
	{
		std::lock_guard jobs_lock(jobs_mutex_);

		std::size_t boosts_applied = 0;
		std::chrono::milliseconds max_wait{0};
		std::chrono::milliseconds total_wait{0};

		for (auto* job : aging_jobs_)
		{
			if (!job)
			{
				continue;
			}

			auto wait = job->wait_time();
			total_wait += wait;

			if (wait > max_wait)
			{
				max_wait = wait;
			}

			// Calculate number of intervals waited
			auto intervals = wait.count() / config_.aging_interval.count();
			if (intervals > 0)
			{
				auto boost = calculate_boost(wait);
				if (boost > 0 && !job->is_max_boosted())
				{
					job->apply_boost(boost);
					++boosts_applied;

					if (job->is_max_boosted())
					{
						std::lock_guard stats_lock(stats_mutex_);
						++stats_.jobs_reached_max_boost;
					}
				}
			}
		}

		if (!aging_jobs_.empty())
		{
			update_stats(boosts_applied, max_wait, total_wait, aging_jobs_.size());
		}

		return boosts_applied;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::calculate_boost(
		std::chrono::milliseconds wait_time) const -> int
	{
		auto intervals = static_cast<double>(wait_time.count()) /
		                 static_cast<double>(config_.aging_interval.count());

		int boost = 0;

		switch (config_.curve)
		{
		case aging_curve::linear:
			boost = static_cast<int>(intervals) * config_.priority_boost_per_interval;
			break;

		case aging_curve::exponential:
			// Exponential: boost increases faster over time
			boost = static_cast<int>(
				std::pow(config_.exponential_factor, intervals) - 1.0
			) * config_.priority_boost_per_interval;
			break;

		case aging_curve::logarithmic:
			// Logarithmic: fast initial boost, slower over time
			if (intervals > 0)
			{
				boost = static_cast<int>(
					std::log(intervals + 1) / std::log(2.0)
				) * config_.priority_boost_per_interval;
			}
			break;
		}

		// Cap at max boost
		return std::min(boost, config_.max_priority_boost);
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::check_starvation() -> void
	{
		if (!config_.starvation_callback)
		{
			return;
		}

		auto threshold = std::chrono::duration_cast<std::chrono::milliseconds>(
			config_.starvation_threshold
		);

		std::lock_guard jobs_lock(jobs_mutex_);

		for (auto* job : aging_jobs_)
		{
			if (!job)
			{
				continue;
			}

			if (job->wait_time() > threshold)
			{
				config_.starvation_callback(job->to_job_info());

				{
					std::lock_guard stats_lock(stats_mutex_);
					++stats_.starvation_alerts;
				}
			}
		}
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::get_starving_jobs() const -> std::vector<job_info>
	{
		std::vector<job_info> result;

		auto threshold = std::chrono::duration_cast<std::chrono::milliseconds>(
			config_.starvation_threshold
		);

		std::lock_guard lock(jobs_mutex_);

		for (auto* job : aging_jobs_)
		{
			if (job && job->wait_time() > threshold)
			{
				result.push_back(job->to_job_info());
			}
		}

		return result;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::get_aging_stats() const -> aging_stats
	{
		std::lock_guard lock(stats_mutex_);
		return stats_;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::reset_aging_stats() -> void
	{
		std::lock_guard lock(stats_mutex_);
		stats_ = aging_stats{};
		stats_start_time_ = std::chrono::steady_clock::now();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::set_aging_config(priority_aging_config config) -> void
	{
		std::lock_guard lock(aging_mutex_);
		config_ = std::move(config);
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::get_aging_config() const
		-> const priority_aging_config&
	{
		return config_;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::enqueue(
		std::unique_ptr<aging_typed_job_t<job_type>>&& value) -> common::VoidResult
	{
		if (!value)
		{
			return common::error_info{
				static_cast<int>(error_code::invalid_argument),
				"Null job",
				"thread_system"
			};
		}

		if (stopped_.load())
		{
			return common::error_info{
				static_cast<int>(error_code::queue_stopped),
				"Queue is stopped",
				"thread_system"
			};
		}

		// Set max boost and capture priority before moving into queue
		value->set_max_boost(config_.max_priority_boost);
		auto priority = value->priority();
		auto* raw_job = value.get();

		// Register for aging tracking in O(1)
		register_aging_job(raw_job);

		// Enqueue to appropriate queue; unregister if enqueue fails to prevent dangling pointer
		auto* queue = get_or_create_queue(priority);
		auto result = queue->enqueue(std::move(value));
		if (result.is_err())
		{
			unregister_aging_job(raw_job);
		}
		return result;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::register_aging_job(
		aging_typed_job_t<job_type>* job) -> void
	{
		if (!job)
		{
			return;
		}

		std::lock_guard lock(jobs_mutex_);
		if (job->aging_index() != aging_typed_job_t<job_type>::kNotTrackedIndex)
		{
			return;
		}
		job->set_aging_index(aging_jobs_.size());
		aging_jobs_.push_back(job);
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::unregister_aging_job(
		aging_typed_job_t<job_type>* job) -> void
	{
		if (!job)
		{
			return;
		}

		std::lock_guard lock(jobs_mutex_);
		const std::size_t idx = job->aging_index();
		if (idx == aging_typed_job_t<job_type>::kNotTrackedIndex ||
		    idx >= aging_jobs_.size() ||
		    aging_jobs_[idx] != job)
		{
			return;
		}

		auto* last = aging_jobs_.back();
		aging_jobs_[idx] = last;
		if (last && last != job)
		{
			last->set_aging_index(idx);
		}
		aging_jobs_.pop_back();
		job->set_aging_index(aging_typed_job_t<job_type>::kNotTrackedIndex);
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::update_stats(
		std::size_t boosts_applied,
		std::chrono::milliseconds max_wait,
		std::chrono::milliseconds total_wait,
		std::size_t job_count) -> void
	{
		std::lock_guard lock(stats_mutex_);

		stats_.total_boosts_applied += boosts_applied;

		if (max_wait > stats_.max_wait_time)
		{
			stats_.max_wait_time = max_wait;
		}

		if (job_count > 0)
		{
			stats_.avg_wait_time = std::chrono::milliseconds{
				total_wait.count() / static_cast<long long>(job_count)
			};
		}

		// Calculate boost rate (boosts per second)
		auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::steady_clock::now() - stats_start_time_
		);
		if (elapsed.count() > 0)
		{
			stats_.boost_rate = static_cast<double>(stats_.total_boosts_applied) /
			                    static_cast<double>(elapsed.count());
		}
	}

	// ============================================
	// typed_job_queue_t compatible API implementation
	// ============================================

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::get_or_create_queue(const job_type& type) -> queue_type*
	{
		if constexpr (kUseFixedQueues)
		{
			const auto idx = static_cast<std::size_t>(type);
			if (idx < fast_queues_.size())
			{
				return fast_queues_[idx].get();
			}
		}

		{
			std::shared_lock read_lock(queues_mutex_);
			auto it = job_queues_.find(type);
			if (it != job_queues_.end())
			{
				return it->second.get();
			}
		}

		std::unique_lock write_lock(queues_mutex_);
		auto [it, inserted] = job_queues_.try_emplace(type, nullptr);
		if (inserted)
		{
			it->second = std::make_unique<queue_type>();
			has_fallback_queues_.store(true, std::memory_order_release);
		}
		return it->second.get();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::enqueue(std::unique_ptr<job>&& value) -> common::VoidResult
	{
		if (!value)
		{
			return common::error_info{
				static_cast<int>(error_code::invalid_argument),
				"Null job",
				"thread_system"
			};
		}

		if (stopped_.load())
		{
			return common::error_info{
				static_cast<int>(error_code::queue_stopped),
				"Queue is stopped",
				"thread_system"
			};
		}

		// For non-typed jobs, use default priority
		auto* queue = get_or_create_queue(job_type{});
		return queue->enqueue(std::move(value));
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::enqueue(
		std::unique_ptr<typed_job_t<job_type>>&& value) -> common::VoidResult
	{
		if (!value)
		{
			return common::error_info{
				static_cast<int>(error_code::invalid_argument),
				"Null job",
				"thread_system"
			};
		}

		if (stopped_.load())
		{
			return common::error_info{
				static_cast<int>(error_code::queue_stopped),
				"Queue is stopped",
				"thread_system"
			};
		}

		auto priority = value->priority();
		auto* queue = get_or_create_queue(priority);
		return queue->enqueue(std::move(value));
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::enqueue_batch(
		std::vector<std::unique_ptr<typed_job_t<job_type>>>&& jobs) -> common::VoidResult
	{
		for (auto& job : jobs)
		{
			auto result = enqueue(std::move(job));
			if (result.is_err())
			{
				return result;
			}
		}
		return common::ok();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::dequeue() -> common::Result<std::unique_ptr<job>>
	{
		common::Result<std::unique_ptr<job>> dequeued_result = common::error_info{
			static_cast<int>(error_code::job_invalid),
			"No job available",
			"thread_system"
		};

		if constexpr (kUseFixedQueues)
		{
			for (const auto& queue : fast_queues_)
			{
				if (queue)
				{
					auto result = queue->try_dequeue();
					if (result.is_ok())
					{
						dequeued_result = std::move(result);
						break;
					}
				}
			}
		}

		if (dequeued_result.is_err() &&
		    (!kUseFixedQueues || has_fallback_queues_.load(std::memory_order_acquire)))
		{
			std::shared_lock lock(queues_mutex_);

			for (auto& [type, queue] : job_queues_)
			{
				if (queue)
				{
					auto result = queue->try_dequeue();
					if (result.is_ok())
					{
						dequeued_result = std::move(result);
						break;
					}
				}
			}
		}

		if (dequeued_result.is_ok())
		{
			auto* raw = dequeued_result.value().get();
			if (raw && raw->is_aging_job())
			{
				unregister_aging_job(static_cast<aging_typed_job_t<job_type>*>(raw));
			}
		}

		return dequeued_result;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::try_dequeue_from_priority(const job_type& priority)
		-> std::optional<std::unique_ptr<typed_job_t<job_type>>>
	{
		common::Result<std::unique_ptr<job>> result = common::error_info{
			static_cast<int>(error_code::job_invalid),
			"No job available",
			"thread_system"
		};

		bool checked_fixed = false;
		if constexpr (kUseFixedQueues)
		{
			const auto idx = static_cast<std::size_t>(priority);
			if (idx < fast_queues_.size())
			{
				checked_fixed = true;
				if (fast_queues_[idx])
				{
					result = fast_queues_[idx]->try_dequeue();
				}
			}
		}

		if (!checked_fixed)
		{
			std::shared_lock lock(queues_mutex_);

			auto it = job_queues_.find(priority);
			if (it == job_queues_.end() || !it->second)
			{
				return std::nullopt;
			}

			result = it->second->try_dequeue();
		}

		if (result.is_err())
		{
			return std::nullopt;
		}

		auto dequeued_job = std::move(result.value());
		if (dequeued_job && dequeued_job->is_aging_job())
		{
			unregister_aging_job(static_cast<aging_typed_job_t<job_type>*>(dequeued_job.get()));
			auto* typed_ptr = static_cast<typed_job_t<job_type>*>(
				static_cast<aging_typed_job_t<job_type>*>(dequeued_job.release()));
			return std::unique_ptr<typed_job_t<job_type>>(typed_ptr);
		}

		// Fallback for non-aging typed jobs or plain jobs: check dynamic_cast before releasing ownership
		if (auto* typed_ptr = dynamic_cast<typed_job_t<job_type>*>(dequeued_job.get()))
		{
			dequeued_job.release();
			return std::unique_ptr<typed_job_t<job_type>>(typed_ptr);
		}

		return std::nullopt;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::dequeue(const std::vector<job_type>& types)
		-> common::Result<std::unique_ptr<typed_job_t<job_type>>>
	{
		for (const auto& type : types)
		{
			auto result = try_dequeue_from_priority(type);
			if (result.has_value())
			{
				return std::move(result.value());
			}
		}

		return common::error_info{
			static_cast<int>(error_code::job_invalid),
			"No job available for specified types",
			"thread_system"
		};
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::dequeue(utility_module::span<const job_type> types)
		-> common::Result<std::unique_ptr<typed_job_t<job_type>>>
	{
		for (const auto& type : types)
		{
			auto result = try_dequeue_from_priority(type);
			if (result.has_value())
			{
				return std::move(result.value());
			}
		}

		return common::error_info{
			static_cast<int>(error_code::job_invalid),
			"No job available for specified types",
			"thread_system"
		};
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::clear() -> void
	{
		// Untrack aging pointers before destroying queued job objects so
		// concurrent apply_aging() cannot observe dangling pointers.
		{
			std::lock_guard jobs_lock(jobs_mutex_);
			for (auto* tracked : aging_jobs_)
			{
				if (tracked)
				{
					tracked->set_aging_index(aging_typed_job_t<job_type>::kNotTrackedIndex);
				}
			}
			aging_jobs_.clear();
		}

		if constexpr (kUseFixedQueues)
		{
			for (const auto& queue : fast_queues_)
			{
				if (queue)
				{
					queue->clear();
				}
			}
		}

		if (!kUseFixedQueues || has_fallback_queues_.load(std::memory_order_acquire))
		{
			std::unique_lock lock(queues_mutex_);

			for (auto& [type, queue] : job_queues_)
			{
				if (queue)
				{
					queue->clear();
				}
			}
		}
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::empty(const std::vector<job_type>& types) const -> bool
	{
		return empty(utility_module::span<const job_type>(types.data(), types.size()));
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::empty(utility_module::span<const job_type> types) const -> bool
	{
		bool needs_fallback = false;
		if constexpr (kUseFixedQueues)
		{
			for (const auto& type : types)
			{
				const auto idx = static_cast<std::size_t>(type);
				if (idx < fast_queues_.size())
				{
					if (fast_queues_[idx] && !fast_queues_[idx]->empty())
					{
						return false;
					}
				}
				else
				{
					needs_fallback = true;
				}
			}
			if (!needs_fallback || !has_fallback_queues_.load(std::memory_order_acquire))
			{
				return true;
			}
		}

		std::shared_lock lock(queues_mutex_);

		for (const auto& type : types)
		{
			if constexpr (kUseFixedQueues)
			{
				if (static_cast<std::size_t>(type) < fast_queues_.size())
				{
					continue;
				}
			}
			auto it = job_queues_.find(type);
			if (it != job_queues_.end() && it->second && !it->second->empty())
			{
				return false;
			}
		}

		return true;
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::to_string() const -> std::string
	{
		std::ostringstream oss;
		oss << "aging_typed_job_queue{";
		oss << "aging_running: " << (aging_running_.load() ? "true" : "false");
		oss << ", stopped: " << (stopped_.load() ? "true" : "false");
		oss << ", total_jobs: " << size();
		oss << "}";
		return oss.str();
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::stop() -> void
	{
		stopped_.store(true);

		if constexpr (kUseFixedQueues)
		{
			for (const auto& queue : fast_queues_)
			{
				if (queue)
				{
					queue->stop();
				}
			}
		}

		if (!kUseFixedQueues || has_fallback_queues_.load(std::memory_order_acquire))
		{
			std::unique_lock lock(queues_mutex_);
			for (auto& [type, queue] : job_queues_)
			{
				if (queue)
				{
					queue->stop();
				}
			}
		}
	}

	template <typename job_type>
	auto aging_typed_job_queue_t<job_type>::size() const -> std::size_t
	{
		std::size_t total = 0;

		if constexpr (kUseFixedQueues)
		{
			for (const auto& queue : fast_queues_)
			{
				if (queue)
				{
					total += queue->size();
				}
			}
		}

		if (!kUseFixedQueues || has_fallback_queues_.load(std::memory_order_acquire))
		{
			std::shared_lock lock(queues_mutex_);

			for (const auto& [type, queue] : job_queues_)
			{
				if (queue)
				{
					total += queue->size();
				}
			}
		}

		return total;
	}

	// Explicit template instantiation for job_types
	template class aging_typed_job_queue_t<job_types>;

} // namespace kcenon::thread
