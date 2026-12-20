// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#pragma once

/**
 * @file thread_pool_impl.h
 * @brief Template method implementations for thread_pool
 * @date 2025-01-11
 *
 * This file contains template method implementations for the thread_pool class.
 * It is automatically included by thread_pool.h and should not be included directly.
 *
 * Separated from thread_pool.h to reduce header size and improve compilation times.
 */

#include <kcenon/thread/core/error_handling.h>
#include <kcenon/thread/core/future_job.h>
#include <kcenon/thread/utils/batch_operations.h>

#include <atomic>
#include <condition_variable>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kcenon::thread {

// ============================================================================
// Unified Submit API Implementations
// ============================================================================

template<typename F, typename R>
auto thread_pool::submit(F&& callable, const submit_options& opts)
    -> std::future<R>
{
    using job_t = typed_future_job<std::decay_t<F>, R>;
    auto job_ptr = std::make_unique<job_t>(
        std::forward<F>(callable),
        opts.name.empty() ? "async_job" : opts.name
    );

    auto future = job_ptr->get_future();

    auto result = enqueue(std::move(job_ptr));
    if (result.is_err()) {
        std::promise<R> error_promise;
        error_promise.set_exception(
            std::make_exception_ptr(
                std::runtime_error(result.error().message)
            )
        );
        return error_promise.get_future();
    }

    return future;
}

template<typename F, typename R>
auto thread_pool::submit(std::vector<F>&& callables, const submit_options& opts)
    -> std::vector<std::future<R>>
{
    std::vector<std::future<R>> futures;
    if (callables.empty()) {
        return futures;
    }

    using job_t = typed_future_job<std::decay_t<F>, R>;
    const std::string job_name = opts.name.empty() ? "async_job" : opts.name;

    futures.reserve(callables.size());
    std::vector<std::unique_ptr<job>> jobs;
    jobs.reserve(callables.size());

    for (auto& callable : callables) {
        auto job_ptr = std::make_unique<job_t>(std::move(callable), job_name);
        futures.push_back(job_ptr->get_future());
        jobs.push_back(std::move(job_ptr));
    }

    auto result = enqueue_batch(std::move(jobs));
    if (result.is_err()) {
        const auto err = std::make_exception_ptr(
            std::runtime_error(result.error().message)
        );
        for (auto& future : futures) {
            std::promise<R> error_promise;
            error_promise.set_exception(err);
            future = error_promise.get_future();
        }
    }

    return futures;
}

template<typename F, typename R>
auto thread_pool::submit_wait_all(std::vector<F>&& callables, const submit_options& opts)
    -> std::vector<R>
{
    auto futures = submit<F, R>(std::move(callables), opts);
    return detail::collect_all(futures);
}

namespace detail {

template<typename R>
struct wait_any_state {
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic<bool> completed{false};
    std::atomic<std::size_t> remaining{0};
    bool ready{false};
    std::optional<R> value;
    std::exception_ptr exception;

    void complete_value(R&& result) {
        if (!completed.exchange(true, std::memory_order_acq_rel)) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                value.emplace(std::move(result));
                ready = true;
            }
            cv.notify_one();
        }
    }

    void complete_exception(std::exception_ptr ex) {
        if (!completed.exchange(true, std::memory_order_acq_rel)) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                exception = std::move(ex);
                ready = true;
            }
            cv.notify_one();
        }
    }
};

template<typename F, typename R>
class wait_any_job final : public job {
public:
    wait_any_job(F&& callable, std::shared_ptr<wait_any_state<R>> state, const std::string& name)
        : job(name)
        , callable_(std::move(callable))
        , state_(std::move(state))
    {}

    ~wait_any_job() override {
        if (!ran_ && state_) {
            if (state_->remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                state_->complete_exception(std::make_exception_ptr(
                    std::runtime_error("All tasks discarded before execution")));
            }
        }
    }

    [[nodiscard]] auto do_work() -> common::VoidResult override {
        ran_ = true;
        if (cancellation_token_.is_cancelled()) {
            state_->complete_exception(std::make_exception_ptr(
                std::runtime_error("Job cancelled before execution")));
            return make_error_result(error_code::operation_canceled);
        }

        try {
            R result = callable_();
            state_->complete_value(std::move(result));
        } catch (...) {
            state_->complete_exception(std::current_exception());
            return make_error_result(
                error_code::job_execution_failed,
                "Exception thrown during job execution"
            );
        }

        return common::ok();
    }

private:
    F callable_;
    std::shared_ptr<wait_any_state<R>> state_;
    bool ran_{false};
};

} // namespace detail

template<typename F, typename R>
auto thread_pool::submit_wait_any(std::vector<F>&& callables, const submit_options& opts)
    -> common::Result<R>
{
    if (callables.empty()) {
        return make_error_result<R>(error_code::invalid_argument, "Empty callables vector");
    }

    using state_t = detail::wait_any_state<R>;
    using job_t = detail::wait_any_job<F, R>;

    auto state = std::make_shared<state_t>();
    state->remaining.store(callables.size(), std::memory_order_release);

    const std::string job_name = opts.name.empty() ? "async_job" : opts.name;
    std::vector<std::unique_ptr<job>> jobs;
    jobs.reserve(callables.size());
    for (auto& callable : callables) {
        jobs.push_back(std::make_unique<job_t>(std::move(callable), state, job_name));
    }

    auto enqueue_result = enqueue_batch(std::move(jobs));
    if (enqueue_result.is_err()) {
        return make_error_result<R>(error_code::job_execution_failed, enqueue_result.error().message);
    }

    {
        std::unique_lock<std::mutex> lock(state->mutex);
        state->cv.wait(lock, [&state] { return state->ready; });
    }

    if (state->exception) {
        try {
            std::rethrow_exception(state->exception);
        } catch (const std::exception& e) {
            return make_error_result<R>(error_code::job_execution_failed, e.what());
        } catch (...) {
            return make_error_result<R>(error_code::unknown_error, "Unknown exception in submit_wait_any");
        }
    }

    return common::Result<R>::ok(std::move(*state->value));
}

template<typename T>
auto thread_pool::find_policy(const std::string& name) -> T*
{
    std::scoped_lock<std::mutex> lock(policies_mutex_);

    for (auto& policy : policies_) {
        if (policy && policy->get_name() == name) {
            return dynamic_cast<T*>(policy.get());
        }
    }

    return nullptr;
}

} // namespace kcenon::thread
