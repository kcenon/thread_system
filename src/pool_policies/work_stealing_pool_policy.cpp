// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/pool_policies/work_stealing_pool_policy.h>
#include <kcenon/thread/core/job.h>

namespace kcenon::thread
{

work_stealing_pool_policy::work_stealing_pool_policy(const worker_policy& config)
    : policy_(config)
    , state_(std::make_shared<detail::work_stealing_shared_state>())
{
    state_->enabled.store(config.enable_work_stealing, std::memory_order_release);
    state_->victim_selection.store(config.victim_selection, std::memory_order_release);
}

auto work_stealing_pool_policy::on_enqueue(job& j) -> common::VoidResult
{
    (void)j;  // Job not used, work-stealing doesn't affect enqueue
    return common::ok();
}

void work_stealing_pool_policy::on_job_start(job& j)
{
    (void)j;  // Currently no action needed on job start
}

void work_stealing_pool_policy::on_job_complete(job& j, bool success, const std::exception* error)
{
    (void)j;      // Job not used for work-stealing statistics
    (void)success;
    (void)error;
    // Statistics are tracked through record_successful_steal/record_failed_steal
}

auto work_stealing_pool_policy::get_name() const -> std::string
{
    return "work_stealing_pool_policy";
}

auto work_stealing_pool_policy::is_enabled() const -> bool
{
    return state_->enabled.load(std::memory_order_acquire);
}

void work_stealing_pool_policy::set_enabled(bool enabled)
{
    state_->enabled.store(enabled, std::memory_order_release);
    policy_.enable_work_stealing = enabled;
}

auto work_stealing_pool_policy::get_policy() const -> const worker_policy&
{
    return policy_;
}

void work_stealing_pool_policy::set_policy(const worker_policy& config)
{
    policy_ = config;
    state_->enabled.store(config.enable_work_stealing, std::memory_order_release);
    state_->victim_selection.store(config.victim_selection, std::memory_order_release);
}

auto work_stealing_pool_policy::get_steal_policy() const -> steal_policy
{
    return state_->victim_selection.load(std::memory_order_acquire);
}

void work_stealing_pool_policy::set_steal_policy(steal_policy policy)
{
    policy_.victim_selection = policy;
    state_->victim_selection.store(policy, std::memory_order_release);
}

auto work_stealing_pool_policy::get_max_steal_attempts() const -> std::size_t
{
    return policy_.max_steal_attempts;
}

void work_stealing_pool_policy::set_max_steal_attempts(std::size_t attempts)
{
    policy_.max_steal_attempts = attempts;
}

auto work_stealing_pool_policy::get_steal_backoff() const -> std::chrono::microseconds
{
    return policy_.steal_backoff;
}

void work_stealing_pool_policy::set_steal_backoff(std::chrono::microseconds backoff)
{
    policy_.steal_backoff = backoff;
}

auto work_stealing_pool_policy::get_successful_steals() const -> std::uint64_t
{
    return state_->successful_steals.load(std::memory_order_acquire);
}

auto work_stealing_pool_policy::get_failed_steals() const -> std::uint64_t
{
    return state_->failed_steals.load(std::memory_order_acquire);
}

auto work_stealing_pool_policy::get_jobs_stolen() const -> std::uint64_t
{
    return state_->jobs_stolen.load(std::memory_order_acquire);
}

auto work_stealing_pool_policy::get_local_pops() const -> std::uint64_t
{
    return state_->local_pops.load(std::memory_order_acquire);
}

void work_stealing_pool_policy::reset_stats()
{
    state_->successful_steals.store(0, std::memory_order_release);
    state_->failed_steals.store(0, std::memory_order_release);
    state_->jobs_stolen.store(0, std::memory_order_release);
    state_->local_pops.store(0, std::memory_order_release);
}

void work_stealing_pool_policy::record_successful_steal()
{
    state_->successful_steals.fetch_add(1, std::memory_order_relaxed);
    state_->jobs_stolen.fetch_add(1, std::memory_order_relaxed);
}

void work_stealing_pool_policy::record_batch_steal(std::size_t job_count)
{
    state_->successful_steals.fetch_add(1, std::memory_order_relaxed);
    state_->jobs_stolen.fetch_add(static_cast<std::uint64_t>(job_count), std::memory_order_relaxed);
}

void work_stealing_pool_policy::record_local_pop()
{
    state_->local_pops.fetch_add(1, std::memory_order_relaxed);
}

void work_stealing_pool_policy::record_failed_steal()
{
    state_->failed_steals.fetch_add(1, std::memory_order_relaxed);
}

auto work_stealing_pool_policy::get_shared_state() const noexcept
    -> std::shared_ptr<detail::work_stealing_shared_state>
{
    return state_;
}

} // namespace kcenon::thread
