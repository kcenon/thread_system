// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#pragma once

/**
 * @file cancellation_token.h
 * @brief Implementation of a cancellation token for cooperative cancellation
 */

#include <kcenon/thread/core/error_handling.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace kcenon::thread {

/**
 * @class cancellation_token
 * @brief Provides a mechanism for cooperative cancellation of operations
 *
 * Cancellation tokens allow long-running operations to be gracefully canceled.
 * They are particularly useful for worker threads that need to be notified
 * when their work should be aborted.
 */
class cancellation_token {
private:
    // Private implementation to allow copying/moving the token
    struct token_state {
        std::atomic<bool> is_cancelled{false};
        std::vector<std::function<void()>> callbacks;
        std::mutex callback_mutex;
    };
    
    std::shared_ptr<token_state> state_;
    
    // Private constructor that takes a state
    explicit cancellation_token(std::shared_ptr<token_state> state)
        : state_(std::move(state)) {}

    // Private constructor for empty/null token (zero allocation)
    explicit cancellation_token(std::nullptr_t) noexcept
        : state_(nullptr) {}
    
public:
    // Default constructor creates a new token
    cancellation_token() : state_(std::make_shared<token_state>()) {}
    
    // Allow copy/move operations
    cancellation_token(const cancellation_token&) = default;
    cancellation_token& operator=(const cancellation_token&) = default;
    cancellation_token(cancellation_token&&) = default;
    cancellation_token& operator=(cancellation_token&&) = default;
    
    /**
     * @brief Creates a new cancellation token
     * @return A new cancellation token
     */
    static cancellation_token create() {
        return cancellation_token();
    }

    /**
     * @brief Creates an empty (unallocated) cancellation token
     * @return An empty cancellation token that is never cancelled
     */
    [[nodiscard]] static cancellation_token create_empty() noexcept {
        return cancellation_token(nullptr);
    }

    /**
     * @brief Checks whether this token has no underlying shared state
     * @return true if empty/unallocated, false otherwise
     */
    [[nodiscard]] bool is_empty() const noexcept {
        return state_ == nullptr;
    }
    
    /**
     * @brief Creates a linked token that is canceled when any of the parent tokens are canceled
     * @param tokens The parent tokens
     * @return A new token linked to the parents
     * 
     * @note Uses weak_ptr to avoid circular references and memory leaks
     */
    static cancellation_token create_linked(std::initializer_list<cancellation_token> tokens) {
        auto new_token = create();
        auto new_state_weak = std::weak_ptr<token_state>(new_token.state_);
        
        for (const auto& token : tokens) {
            if (!token.state_) {
                continue;
            }
            auto token_copy = token;
            token_copy.register_callback([new_state_weak]() {
                if (auto state = new_state_weak.lock()) {
                    // Directly set the cancelled flag and invoke callbacks
                    std::vector<std::function<void()>> callbacks_to_invoke;

                    {
                        std::lock_guard<std::mutex> lock(state->callback_mutex);
                        bool was_cancelled = state->is_cancelled.exchange(true, std::memory_order_release);
                        if (!was_cancelled) {
                            callbacks_to_invoke = std::move(state->callbacks);
                            state->callbacks.clear();
                        }
                    }

                    for (const auto& callback : callbacks_to_invoke) {
                        callback();
                    }
                }
            });
        }
        
        return new_token;
    }
    
    /**
     * @brief Cancels the operation
     *
     * Sets the token to the canceled state and invokes all registered callbacks.
     *
     * Memory Ordering:
     * - Uses memory_order_release to ensure all prior writes are visible
     *   to threads that subsequently observe the cancellation
     *
     * @note This method is thread-safe and guarantees callbacks are invoked exactly once.
     */
    void cancel() {
        if (!state_) {
            return;
        }
        std::vector<std::function<void()>> callbacks_to_invoke;

        {
            std::lock_guard<std::mutex> lock(state_->callback_mutex);
            bool was_cancelled = state_->is_cancelled.exchange(true, std::memory_order_release);
            if (!was_cancelled) {
                // Move callbacks to local vector to avoid holding lock during invocation
                callbacks_to_invoke = std::move(state_->callbacks);
                state_->callbacks.clear();
            }
        }

        // Invoke callbacks outside the lock to prevent deadlock
        for (const auto& callback : callbacks_to_invoke) {
            callback();
        }
    }

    /**
     * @brief Checks if the token has been canceled
     *
     * Memory Ordering:
     * - Uses memory_order_acquire to ensure proper synchronization
     *   with the cancellation thread's release operation
     *
     * @return true if the token has been canceled, false otherwise
     */
    [[nodiscard]] bool is_cancelled() const {
        return state_ && state_->is_cancelled.load(std::memory_order_acquire);
    }
    
    /**
     * @brief Checks if the token has been canceled and returns an error result
     * @return common::VoidResult — error with operation_canceled if cancelled,
     *         success otherwise
     */
    [[nodiscard]] common::VoidResult check_cancelled() const {
        if (is_cancelled()) {
            return make_error_result(error_code::operation_canceled);
        }
        return common::ok();
    }
    
    /**
     * @brief Registers a callback to be invoked when the token is canceled
     * @param callback The function to call when the token is canceled
     *
     * If the token is already canceled, the callback is invoked immediately.
     *
     * Memory Ordering:
     * - Uses memory_order_acquire when checking cancellation status
     *   to synchronize with the cancel() operation
     *
     * @note This method is thread-safe and guarantees the callback is called exactly once.
     */
    void register_callback(std::function<void()> callback) {
        if (!state_) {
            return;
        }
        std::unique_lock<std::mutex> lock(state_->callback_mutex);

        // Check cancellation state while holding the lock
        if (state_->is_cancelled.load(std::memory_order_acquire)) {
            lock.unlock();
            callback();
            return;
        }

        // Add callback while still holding the lock
        state_->callbacks.push_back(std::move(callback));
    }
};

} // namespace kcenon::thread