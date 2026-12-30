// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#pragma once

/**
 * @file future_job.h
 * @brief Job wrapper that provides std::future for async result returns
 *
 * This file provides the future_job template class that wraps callables with
 * std::promise to enable async result retrieval through std::future.
 */

#include <kcenon/thread/core/job.h>
#include <kcenon/thread/core/job_slab_allocator.h>
#include <kcenon/thread/core/error_handling.h>

#include <functional>
#include <future>
#include <memory>
#include <type_traits>

namespace kcenon::thread {

namespace detail {

template<typename Callable, typename R>
[[nodiscard]] inline auto execute_promise_task(Callable& callable,
                                               std::promise<R>& promise,
                                               const cancellation_token& token)
    -> common::VoidResult
{
    if (token.is_cancelled()) {
        promise.set_exception(
            std::make_exception_ptr(
                std::runtime_error("Job cancelled before execution")
            )
        );
        return make_error_result(error_code::operation_canceled);
    }

    try {
        if constexpr (std::is_void_v<R>) {
            callable();
            promise.set_value();
        } else {
            promise.set_value(callable());
        }
    } catch (...) {
        promise.set_exception(std::current_exception());
        return make_error_result(
            error_code::job_execution_failed,
            "Exception thrown during job execution"
        );
    }

    return common::ok();
}

} // namespace detail

/**
 * @class future_job
 * @brief A job that wraps a callable and provides a future for its result.
 *
 * @tparam R The return type of the callable
 *
 * Used when callers explicitly construct a type-erased @c future_job<R>.
 * For inline single-allocation submission via @c thread_pool::submit(), see
 * @c typed_future_job<F, R>.
 *
 * ### Thread Safety
 * - The promise is embedded directly in future_job, which is owned by a
 *   unique_ptr until execution finishes.
 * - The future can be retrieved before or after job execution.
 *
 * ### Exception Handling
 * - Any exception thrown by the callable is captured and stored in the
 *   promise, to be rethrown when get() is called on the future.
 */
template<typename R>
class future_job : public job {
public:
    /**
     * @brief Constructs a future_job from a callable
     *
     * @tparam F Callable type (function, lambda, functor, etc.)
     * @param callable The function to execute
     * @param name Optional name for the job (default: "future_job")
     *
     * @note The callable must be invocable with no arguments and return R.
     */
    template<typename F,
             typename = std::enable_if_t<std::is_invocable_r_v<R, F>>>
    explicit future_job(F&& callable, const std::string& name = "future_job")
        : job(name)
        , callable_(std::forward<F>(callable))
        , promise_()
    {}

    /**
     * @brief Get the future associated with this job
     *
     * @return A std::future that will hold the result of the callable
     *
     * @note This method should be called before the job is executed.
     *       The future remains valid after the job is moved.
     */
    [[nodiscard]] auto get_future() -> std::future<R> {
        return promise_.get_future();
    }

protected:
    /**
     * @brief Executes the callable and sets the promise value
     *
     * @return common::VoidResult indicating success or failure
     */
    [[nodiscard]] auto do_work() -> common::VoidResult override {
        return detail::execute_promise_task(callable_, promise_, cancellation_token_);
    }

private:
    std::function<R()> callable_;
    std::promise<R> promise_;
};

/**
 * @class typed_future_job
 * @brief Future job storing a concrete callable inline without std::function type erasure.
 *
 * @tparam Callable Decayed callable type (supports move-only and large captures)
 * @tparam R Expected return type
 */
template<typename Callable, typename R>
class typed_future_job final : public job {
public:
    KCENON_THREAD_DEFINE_FINAL_SLAB_OPERATORS(typed_future_job)

    template<typename Fn,
             typename = std::enable_if_t<std::is_invocable_r_v<R, Fn>>>
    explicit typed_future_job(Fn&& callable, const std::string& name = "future_job")
        : job(name)
        , callable_(std::forward<Fn>(callable))
        , promise_()
    {}

    [[nodiscard]] auto get_future() -> std::future<R> {
        return promise_.get_future();
    }

protected:
    [[nodiscard]] auto do_work() -> common::VoidResult override {
        return detail::execute_promise_task(callable_, promise_, cancellation_token_);
    }

private:
    Callable callable_;
    std::promise<R> promise_;
};

} // namespace kcenon::thread
