// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#pragma once

/**
 * @file cancellable_future.h
 * @brief Future wrapper with cancellation support
 *
 * This file provides the cancellable_future template class that wraps
 * std::future with cancellation_token integration for cooperative cancellation.
 */

#include <kcenon/thread/core/cancellation_token.h>
#include <kcenon/thread/core/error_handling.h>

#include <chrono>
#include <future>
#include <optional>

namespace kcenon::thread {

/**
 * @class cancellable_future
 * @brief A future wrapper that supports cancellation
 *
 * @tparam R The result type of the future
 *
 * This class wraps a std::future and a cancellation_token together,
 * providing unified access to both the result and cancellation status.
 *
 * ### Thread Safety
 * - All methods are thread-safe.
 * - The cancellation token can be shared across multiple contexts.
 *
 * ### Usage Example
 * @code
 * auto [future, token] = pool->submit_cancellable([] {
 *     // Long-running work
 *     return compute_result();
 * });
 *
 * // Later, if we need to cancel:
 * future.cancel();
 *
 * // Or wait with timeout:
 * if (auto result = future.get_for(std::chrono::seconds(5))) {
 *     process(*result);
 * } else {
 *     handle_timeout();
 * }
 * @endcode
 */
template<typename R>
class cancellable_future {
public:
    using value_type = R;

    /**
     * @brief Construct a cancellable_future
     *
     * @param future The underlying std::future
     * @param token The cancellation token for this operation
     */
    cancellable_future(std::future<R> future, cancellation_token token)
        : future_(std::move(future))
        , token_(std::move(token))
    {}

    // Destructor
    ~cancellable_future() = default;

    // Delete copy operations
    cancellable_future(const cancellable_future&) = delete;
    cancellable_future& operator=(const cancellable_future&) = delete;

    // Allow move operations
    cancellable_future(cancellable_future&&) noexcept = default;
    cancellable_future& operator=(cancellable_future&&) noexcept = default;

    /**
     * @brief Wait for and retrieve the result
     *
     * @return common::Result<R> containing the value on success, or an error
     *         if the operation was cancelled or threw an exception
     *
     * This method blocks until the result is ready or the operation
     * is cancelled.
     */
    [[nodiscard]] auto get() -> common::Result<R> {
        if (token_.is_cancelled()) {
            return make_error_result<R>(error_code::operation_canceled);
        }
        try {
            return common::Result<R>::ok(future_.get());
        } catch (const std::exception& e) {
            return make_error_result<R>(error_code::job_execution_failed, e.what());
        } catch (...) {
            return make_error_result<R>(error_code::unknown_error, "Unknown exception in future");
        }
    }

    /**
     * @brief Wait for the result with timeout
     *
     * @param timeout Maximum time to wait
     * @return common::Result<std::optional<R>> containing the value if ready,
     *         std::nullopt on timeout, or an error if cancelled/failed
     *
     * This method waits up to the specified timeout for the result.
     * Returns std::nullopt in the Result if the timeout expires.
     */
    [[nodiscard]] auto get_for(std::chrono::milliseconds timeout)
        -> common::Result<std::optional<R>>
    {
        if (token_.is_cancelled()) {
            return make_error_result<std::optional<R>>(error_code::operation_canceled);
        }

        auto status = future_.wait_for(timeout);
        if (status == std::future_status::ready) {
            try {
                return common::Result<std::optional<R>>::ok(future_.get());
            } catch (const std::exception& e) {
                return make_error_result<std::optional<R>>(
                    error_code::job_execution_failed, e.what());
            } catch (...) {
                return make_error_result<std::optional<R>>(
                    error_code::unknown_error, "Unknown exception in future");
            }
        }
        return common::Result<std::optional<R>>::ok(std::nullopt);
    }

    /**
     * @brief Check if the result is ready
     *
     * @return true if the result is available, false otherwise
     */
    [[nodiscard]] auto is_ready() const -> bool {
        return future_.wait_for(std::chrono::seconds(0)) ==
               std::future_status::ready;
    }

    /**
     * @brief Check if the operation was cancelled
     *
     * @return true if cancellation was requested, false otherwise
     */
    [[nodiscard]] auto is_cancelled() const -> bool {
        return token_.is_cancelled();
    }

    /**
     * @brief Request cancellation of the operation
     *
     * This signals the associated job to stop. The job must
     * cooperatively check its cancellation token for this to
     * have effect.
     */
    void cancel() {
        token_.cancel();
    }

    /**
     * @brief Check if the future is valid
     *
     * @return true if the future has a shared state, false otherwise
     */
    [[nodiscard]] auto valid() const -> bool {
        return future_.valid();
    }

    /**
     * @brief Wait for the result to become ready
     *
     * Blocks until the result is available.
     */
    void wait() const {
        future_.wait();
    }

    /**
     * @brief Wait for the result with timeout
     *
     * @param timeout Maximum time to wait
     * @return The future status after waiting
     */
    template<typename Rep, typename Period>
    [[nodiscard]] auto wait_for(const std::chrono::duration<Rep, Period>& timeout) const
        -> std::future_status
    {
        return future_.wait_for(timeout);
    }

    /**
     * @brief Get the cancellation token
     *
     * @return A copy of the cancellation token
     */
    [[nodiscard]] auto get_token() const -> cancellation_token {
        return token_;
    }

private:
    mutable std::future<R> future_;
    cancellation_token token_;
};

/**
 * @brief Specialization for void return type
 */
template<>
class cancellable_future<void> {
public:
    using value_type = void;

    cancellable_future(std::future<void> future, cancellation_token token)
        : future_(std::move(future))
        , token_(std::move(token))
    {}

    ~cancellable_future() = default;

    cancellable_future(const cancellable_future&) = delete;
    cancellable_future& operator=(const cancellable_future&) = delete;
    cancellable_future(cancellable_future&&) noexcept = default;
    cancellable_future& operator=(cancellable_future&&) noexcept = default;

    [[nodiscard]] auto get() -> common::VoidResult {
        if (token_.is_cancelled()) {
            return make_error_result(error_code::operation_canceled);
        }
        try {
            future_.get();
            return common::ok();
        } catch (const std::exception& e) {
            return make_error_result(error_code::job_execution_failed, e.what());
        } catch (...) {
            return make_error_result(error_code::unknown_error, "Unknown exception in future");
        }
    }

    [[nodiscard]] auto get_for(std::chrono::milliseconds timeout) -> common::Result<bool> {
        if (token_.is_cancelled()) {
            return make_error_result<bool>(error_code::operation_canceled);
        }

        auto status = future_.wait_for(timeout);
        if (status == std::future_status::ready) {
            try {
                future_.get();
                return common::Result<bool>::ok(true);
            } catch (const std::exception& e) {
                return make_error_result<bool>(error_code::job_execution_failed, e.what());
            } catch (...) {
                return make_error_result<bool>(error_code::unknown_error, "Unknown exception in future");
            }
        }
        return common::Result<bool>::ok(false);
    }

    [[nodiscard]] auto is_ready() const -> bool {
        return future_.wait_for(std::chrono::seconds(0)) ==
               std::future_status::ready;
    }

    [[nodiscard]] auto is_cancelled() const -> bool {
        return token_.is_cancelled();
    }

    void cancel() {
        token_.cancel();
    }

    [[nodiscard]] auto valid() const -> bool {
        return future_.valid();
    }

    void wait() const {
        future_.wait();
    }

    template<typename Rep, typename Period>
    [[nodiscard]] auto wait_for(const std::chrono::duration<Rep, Period>& timeout) const
        -> std::future_status
    {
        return future_.wait_for(timeout);
    }

    [[nodiscard]] auto get_token() const -> cancellation_token {
        return token_;
    }

private:
    mutable std::future<void> future_;
    cancellation_token token_;
};

} // namespace kcenon::thread
