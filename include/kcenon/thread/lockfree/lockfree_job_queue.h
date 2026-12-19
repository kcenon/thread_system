// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file lockfree_job_queue.h
 * @brief Lock-free MPMC job queue using Michael-Scott algorithm with hazard pointers.
 *
 * @see job_queue For the mutex-based alternative
 * @see adaptive_job_queue For the auto-switching wrapper
 */

#pragma once

#include <kcenon/thread/core/job.h>
#include <kcenon/thread/core/safe_hazard_pointer.h>
#include <kcenon/thread/core/error_handling.h>
#include <kcenon/thread/interfaces/scheduler_interface.h>
#include <kcenon/thread/interfaces/queue_capabilities_interface.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>

namespace kcenon::thread {

namespace detail {

/**
 * @class lockfree_job_queue
 * @brief Lock-free Multi-Producer Multi-Consumer (MPMC) job queue (Internal implementation)
 *
 * This class implements a lock-free MPMC queue using the Michael-Scott algorithm
 * with Safe Hazard Pointers for memory reclamation. Every load and
 * compare-exchange of head_ and tail_ is memory_order_seq_cst, as the hazard
 * pointer ordering contract in safe_hazard_pointer.h requires.
 *
 * Algorithm: Michael-Scott Queue (1996)
 * Memory Reclamation: Safe Hazard Pointers (seq_cst protect / validate / scan)
 *
 * Key Features:
 * - True lock-free operation (no mutexes, no locks)
 * - Safe concurrent access from multiple producers and consumers
 * - Automatic memory reclamation using Safe Hazard Pointers
 * - Correct memory ordering for weak memory model architectures (ARM)
 * - No TLS node pool (eliminates destructor ordering issues)
 * - ABA problem prevention through HP-based protection
 *
 * Performance Characteristics:
 * - Enqueue: O(1) amortized, lock-free with a bounded retry
 * - Dequeue: O(1) amortized, lock-free
 * - Memory overhead: ~256 bytes per thread (hazard pointers)
 *
 * Thread Safety:
 * - All methods are thread-safe
 * - Can be called concurrently from any number of threads
 * - head_ and tail_ use seq_cst; node links use acquire/release
 *
 * @note This implementation is production-safe and resolves TICKET-001 (TLS bug)
 *       and TICKET-002 (weak memory model safety).
 *
 * @see lockfree_job_queue_test.cpp for usage examples
 */
class lockfree_job_queue : public scheduler_interface,
                           public queue_capabilities_interface {
public:
    /**
     * @brief Constructs an empty lock-free job queue
     *
     * Initializes the queue with a dummy node to simplify the algorithm.
     * The dummy node is never removed, allowing concurrent enqueue/dequeue.
     */
    lockfree_job_queue();

    /**
     * @brief Destructor
     *
     * Drains the queue and reclaims all nodes. No other thread may use the
     * queue during or after destruction; nothing rejects such a call.
     */
    ~lockfree_job_queue();

    // Non-copyable and non-movable (queue has shared global state)
    lockfree_job_queue(const lockfree_job_queue&) = delete;
    lockfree_job_queue& operator=(const lockfree_job_queue&) = delete;
    lockfree_job_queue(lockfree_job_queue&&) = delete;
    lockfree_job_queue& operator=(lockfree_job_queue&&) = delete;

    /// Retry budget of enqueue(std::unique_ptr<job>&&).
    static constexpr int default_enqueue_retries = 1000;

    /**
     * @brief Enqueues a job into the queue (thread-safe)
     *
     * @param job Unique pointer to the job to enqueue
     * @return common::VoidResult Success or error
     *
     * Equivalent to enqueue(std::move(job), default_enqueue_retries).
     *
     * Ownership: on success the queue owns the job and @p job is null. On
     * any error the job is not consumed and @p job still owns it, so the
     * caller can retry or dispose of it. This matches job_queue::enqueue().
     *
     * @note Lock-free with a bounded retry: under sustained contention it
     *       gives up with error_code::queue_busy instead of looping forever.
     * @note May back off with a short sleep between retries.
     *
     * Time Complexity: O(1) amortized
     * Memory Ordering: seq_cst on tail_, release when linking the node
     */
    [[nodiscard]] auto enqueue(std::unique_ptr<job>&& job) -> common::VoidResult {
        return enqueue(std::move(job), default_enqueue_retries);
    }

    /**
     * @brief Enqueues a job with an explicit retry budget (thread-safe)
     *
     * @param job Unique pointer to the job to enqueue
     * @param max_retries Number of attempts to link the job before giving up.
     *        With 0 the call fails with error_code::queue_busy without
     *        linking the job.
     * @return common::VoidResult Success or error
     *
     * Same ownership contract as enqueue(std::unique_ptr<job>&&): the job
     * stays with the caller on error.
     */
    [[nodiscard]] auto enqueue(std::unique_ptr<job>&& job, int max_retries) -> common::VoidResult;

    /**
     * @brief Dequeues a job from the queue (thread-safe)
     *
     * @return common::Result<std::unique_ptr<job>> The dequeued job or error
     *
     * @note Lock-free operation (system-wide progress guaranteed)
     * @note Returns error_code::queue_empty when the queue is empty, and
     *       error_code::queue_busy when it gave up after its retry limit
     *       under contention; in that case the queue may still hold jobs
     * @note Uses Hazard Pointers to protect nodes from premature deletion
     * @note Retired nodes are eventually reclaimed by the HP domain
     *
     * Time Complexity: O(1) amortized
     * Memory Ordering: seq_cst on head_ and tail_
     */
    [[nodiscard]] auto dequeue() -> common::Result<std::unique_ptr<job>>;

    /**
     * @brief Tries to dequeue a job without blocking
     *
     * @return common::Result<std::unique_ptr<job>> The dequeued job or empty
     *
     * @note Alias for dequeue() (lock-free queues never block)
     * @note Provided for API compatibility with mutex-based queue
     */
    [[nodiscard]] auto try_dequeue() -> common::Result<std::unique_ptr<job>> {
        return dequeue();
    }

    /**
     * @brief Checks if the queue is empty
     *
     * @return true if queue appears empty, false otherwise
     *
     * @note This is a snapshot view; queue may change immediately after
     * @note Use for hints only, not for synchronization
     */
    [[nodiscard]] auto empty() const -> bool;

    /**
     * @brief Gets approximate queue size
     *
     * @return Approximate number of jobs in queue
     *
     * @note This is a best-effort estimate due to concurrent modifications
     * @note Use for monitoring/debugging, not for correctness
     */
    [[nodiscard]] auto size() const -> std::size_t;

    // ============================================
    // scheduler_interface implementation
    // ============================================

    /**
     * @brief Schedule a job (delegates to enqueue)
     *
     * @param work Job to schedule
     * @return common::VoidResult Success or error
     *
     * @note Part of scheduler_interface
     */
    auto schedule(std::unique_ptr<job>&& work) -> common::VoidResult override {
        return enqueue(std::move(work));
    }

    /**
     * @brief Get next job (delegates to dequeue)
     *
     * @return common::Result<std::unique_ptr<job>> The dequeued job or error
     *
     * @note Part of scheduler_interface
     */
    auto get_next_job() -> common::Result<std::unique_ptr<job>> override {
        return dequeue();
    }

    // ============================================
    // queue_capabilities_interface implementation
    // ============================================

    /**
     * @brief Returns capabilities of lockfree_job_queue
     *
     * @return queue_capabilities with lock-free characteristics
     *
     * @warning size() is APPROXIMATE, empty() is NON-ATOMIC
     *
     * Capabilities:
     * - exact_size: false (approximate only due to concurrent modifications)
     * - atomic_empty_check: false (snapshot view, may change immediately)
     * - lock_free: true (uses lock-free Michael-Scott algorithm)
     * - wait_free: false (enqueue and dequeue are lock-free and give up after a retry limit)
     * - supports_batch: false (no batch operations available)
     * - supports_blocking_wait: false (spin-wait only via try_dequeue)
     * - supports_stop: false (no stop() method available)
     */
    [[nodiscard]] auto get_capabilities() const -> queue_capabilities override {
        return queue_capabilities{
            .exact_size = false,             // Approximate only
            .atomic_empty_check = false,     // Non-atomic
            .lock_free = true,               // Lock-free implementation
            .wait_free = false,              // Not wait-free
            .supports_batch = false,         // No batch operations
            .supports_blocking_wait = false, // Spin-wait only
            .supports_stop = false           // No stop() method
        };
    }

private:
    /**
     * @brief Internal queue node structure
     *
     * Nodes use atomic pointers for lock-free traversal.
     * Each node holds one job (or nullptr for dummy node).
     */
    struct node {
        std::unique_ptr<job> data;          // Payload (nullptr for dummy node)
        std::atomic<node*> next{nullptr};   // Next node in queue

        node() : data(nullptr), next(nullptr) {}

        explicit node(std::unique_ptr<job>&& job_data)
            : data(std::move(job_data))
            , next(nullptr) {}
    };

    /**
     * @brief Lock-free node freelist (Treiber stack) for node recycling
     *
     * Reduces heap allocations by reusing retired queue nodes. Nodes are
     * returned to the pool via hazard pointer reclamation callbacks and
     * acquired on enqueue instead of calling new.
     *
     * Shared via shared_ptr so retire callbacks remain valid after queue
     * destruction (the hazard pointer domain is a process-wide singleton
     * and may invoke deleters after the queue is destroyed).
     *
     * ABA: a pop compares only the head pointer, so it would be wrong if the
     * head node left the list and came back between reading its next pointer
     * and the compare-exchange. acquire() prevents that with a hazard
     * pointer: a node returns to the list only through hazard pointer
     * reclamation, which skips a node that is protected. For this to hold,
     * release() must only be called from the reclamation callback or for a
     * node that was never shared (see retire_node()).
     */
    class node_pool {
    public:
        static constexpr std::size_t kShardCount = 16;

        node_pool() = default;

        ~node_pool() {
            // Drain all sharded freelists and delete all pooled nodes
            for (auto& s : shards_) {
                node* head = s.free_list.load(std::memory_order_relaxed);
                while (head) {
                    node* next = head->next.load(std::memory_order_relaxed);
                    delete head;
                    head = next;
                }
            }
        }

        // Non-copyable, non-movable
        node_pool(const node_pool&) = delete;
        node_pool& operator=(const node_pool&) = delete;

        /**
         * @brief Acquire a node from the caller's shard (or steal from a sibling shard),
         *        falling back to allocation when all shards are empty.
         */
        node* acquire(std::unique_ptr<job>&& job_data, safe_hazard_guard& guard) {
            const std::size_t home = shard_index();
            if (node* head = pop_shard(shards_[home], guard)) {
                head->data = std::move(job_data);
                head->next.store(nullptr, std::memory_order_relaxed);
                return head;
            }
            for (std::size_t offset = 1; offset < kShardCount; ++offset) {
                auto& candidate = shards_[(home + offset) & (kShardCount - 1)];
                if (candidate.free_list.load(std::memory_order_relaxed) == nullptr) {
                    continue;
                }
                if (node* head = pop_shard(candidate, guard)) {
                    head->data = std::move(job_data);
                    head->next.store(nullptr, std::memory_order_relaxed);
                    return head;
                }
            }
            guard.clear();
            return new node(std::move(job_data));
        }

        /**
         * @brief Return a retired node to the reclaiming thread's shard for reuse.
         */
        void release(node* n) {
            if (!n) return;
            n->data.reset();
            auto& target = shards_[shard_index()].free_list;
            node* old_head = target.load(std::memory_order_relaxed);
            do {
                n->next.store(old_head, std::memory_order_relaxed);
            } while (!target.compare_exchange_weak(
                old_head, n,
                std::memory_order_release,
                std::memory_order_relaxed));
        }

    private:
        struct alignas(64) shard {
            std::atomic<node*> free_list{nullptr};
        };

        [[nodiscard]] static auto shard_index() noexcept -> std::size_t {
            static std::atomic<std::size_t> next_shard{0};
            thread_local const std::size_t idx =
                next_shard.fetch_add(1, std::memory_order_relaxed) & (kShardCount - 1);
            return idx;
        }

        static node* pop_shard(shard& target, safe_hazard_guard& guard) {
            while (true) {
                node* head = target.free_list.load(std::memory_order_seq_cst);
                if (head == nullptr) {
                    return nullptr;
                }

                // Protect the head, then validate before dereferencing next.
                guard.protect(head);
                if (head != target.free_list.load(std::memory_order_seq_cst)) {
                    continue;
                }

                node* next = head->next.load(std::memory_order_acquire);
                if (target.free_list.compare_exchange_weak(
                        head, next,
                        std::memory_order_seq_cst,
                        std::memory_order_relaxed)) {
                    guard.clear();
                    return head;
                }
            }
        }

        std::array<shard, kShardCount> shards_{};
    };

    static constexpr std::size_t kSizeStripes = 16;
    struct alignas(64) size_stripe {
        std::atomic<std::ptrdiff_t> count{0};
    };

    [[nodiscard]] static auto size_stripe_index() noexcept -> std::size_t {
        static std::atomic<std::size_t> next_stripe{0};
        thread_local const std::size_t idx =
            next_stripe.fetch_add(1, std::memory_order_relaxed) & (kSizeStripes - 1);
        return idx;
    }

    /// Retire a node through hazard pointers, recycling via pool on reclamation
    void retire_node(node* n);

    // Queue state: head and tail pointers on separate cache lines to avoid
    // false sharing between concurrent producers and consumers.
    alignas(64) std::atomic<node*> head_;  // Dequeue end (seq_cst for HP)
    alignas(64) std::atomic<node*> tail_;  // Enqueue end (seq_cst for HP)

    // Node pool for recycling retired nodes (shared_ptr for capture safety)
    alignas(64) std::shared_ptr<node_pool> pool_;

    // Hazard pointer domain for safe memory reclamation
    // Requires seq_cst on head_/tail_; see the ordering contract in safe_hazard_pointer.h
    using node_hp_domain = typed_safe_hazard_domain<node>;

    // Sharded statistics counters (relaxed, summed on size() reads)
    alignas(64) mutable std::array<size_stripe, kSizeStripes> size_stripes_{};
};

}  // namespace detail

}  // namespace kcenon::thread
