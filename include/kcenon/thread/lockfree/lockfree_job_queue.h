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
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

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
class alignas(64) lockfree_job_queue : public scheduler_interface,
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
     * @brief Dequeues up to @p max_batch jobs into @p out using a single hazard guard and FAA claim.
     */
    [[nodiscard]] auto dequeue_batch_into(
        std::vector<std::unique_ptr<job>>& out,
        std::size_t max_batch,
        std::size_t worker_count = 1) -> std::size_t;

    /**
     * @brief Spins up to @p spin_count iterations protecting head with a single hazard guard,
     *        returning a job immediately when work becomes visible or stopping when @p stop_flag trips.
     */
    [[nodiscard]] auto spin_wait_dequeue(int spin_count, const std::atomic<bool>& stop_flag)
        -> common::Result<std::unique_ptr<job>>;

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
    static constexpr std::size_t kSegmentCapacity = 256;
    static constexpr std::uintptr_t kEmpty = 0;
    static constexpr std::uintptr_t kTaken = 1;

    // Permute sequential slot indices across all 32 cache lines of a 256-slot
    // array so concurrent FAA claimers rarely collide on the same 64B line.
    [[nodiscard]] static constexpr auto slot_index(std::size_t idx) noexcept -> std::size_t {
        return ((idx & 31u) << 3u) | ((idx >> 5u) & 7u);
    }

    /**
     * @brief Fixed-capacity ring segment of atomic job pointer slots.
     */
    struct alignas(64) segment {
        alignas(64) std::atomic<std::size_t> enqueue_pos{0};
        alignas(64) std::atomic<std::size_t> dequeue_pos{0};
        alignas(64) std::atomic<segment*> next{nullptr};
        alignas(64) std::array<std::atomic<std::uintptr_t>, kSegmentCapacity> slots{};

        segment() noexcept = default;
    };

    /**
     * @brief 16-way sharded lock-free segment freelist recycled via hazard pointers.
     *
     * Uses hazard slot 1 inside acquire() so callers protecting tail_segment_ in
     * slot 0 retain protection across pool pops.
     */
    class segment_pool {
    public:
        static constexpr std::size_t kShardCount = 16;

        segment_pool() = default;

        ~segment_pool() {
            for (auto& s : shards_) {
                segment* head = s.free_list.load(std::memory_order_relaxed);
                while (head) {
                    segment* next = head->next.load(std::memory_order_relaxed);
                    delete head;
                    head = next;
                }
            }
        }

        segment_pool(const segment_pool&) = delete;
        segment_pool& operator=(const segment_pool&) = delete;

        [[nodiscard]] segment* acquire(safe_hazard_guard& guard) {
            const std::size_t home = shard_index();
            if (segment* head = pop_shard(shards_[home], guard)) {
                return head;
            }
            for (std::size_t offset = 1; offset < kShardCount; ++offset) {
                auto& candidate = shards_[(home + offset) & (kShardCount - 1)];
                if (candidate.free_list.load(std::memory_order_relaxed) == nullptr) {
                    continue;
                }
                if (segment* head = pop_shard(candidate, guard)) {
                    return head;
                }
            }
            guard.clear_slot(1);
            return new segment();
        }

        void release(segment* seg) {
            if (!seg) return;
            seg->enqueue_pos.store(0, std::memory_order_relaxed);
            seg->dequeue_pos.store(0, std::memory_order_relaxed);
            seg->next.store(nullptr, std::memory_order_relaxed);
            for (auto& slot : seg->slots) {
                slot.store(kEmpty, std::memory_order_relaxed);
            }
            auto& target = shards_[shard_index()].free_list;
            segment* old_head = target.load(std::memory_order_relaxed);
            do {
                seg->next.store(old_head, std::memory_order_relaxed);
            } while (!target.compare_exchange_weak(
                old_head, seg,
                std::memory_order_release,
                std::memory_order_relaxed));
        }

    private:
        struct alignas(64) shard {
            std::atomic<segment*> free_list{nullptr};
        };

        [[nodiscard]] static auto shard_index() noexcept -> std::size_t {
            static std::atomic<std::size_t> next_shard{0};
            thread_local const std::size_t idx =
                next_shard.fetch_add(1, std::memory_order_relaxed) & (kShardCount - 1);
            return idx;
        }

        static segment* pop_shard(shard& target, safe_hazard_guard& guard) {
            while (true) {
                segment* head = target.free_list.load(std::memory_order_seq_cst);
                if (head == nullptr) {
                    return nullptr;
                }

                // Borrow slot 1 so slot 0 remains reserved for the queue head/tail guard.
                guard.protect_slot(1, head);
                if (head != target.free_list.load(std::memory_order_seq_cst)) {
                    continue;
                }

                segment* next = head->next.load(std::memory_order_acquire);
                if (target.free_list.compare_exchange_weak(
                        head, next,
                        std::memory_order_seq_cst,
                        std::memory_order_relaxed)) {
                    guard.clear_slot(1);
                    head->next.store(nullptr, std::memory_order_relaxed);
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

    /// Retire a segment through hazard pointers, recycling via segment_pool on reclamation.
    void retire_segment(segment* seg);

    /// Shared dequeue helper reusing an already-acquired safe_hazard_guard.
    [[nodiscard]] auto dequeue_with_guard(safe_hazard_guard& hp)
        -> common::Result<std::unique_ptr<job>>;

    // Queue state: head and tail segment pointers on separate cache lines.
    alignas(64) std::atomic<segment*> head_segment_{nullptr};
    alignas(64) std::atomic<segment*> tail_segment_{nullptr};

    // Segment pool for recycling retired segments (shared_ptr keeps deleter safe).
    alignas(64) std::shared_ptr<segment_pool> pool_;

    // Sharded statistics counters (relaxed, summed on size() reads).
    alignas(64) mutable std::array<size_stripe, kSizeStripes> size_stripes_{};
};

}  // namespace detail

}  // namespace kcenon::thread
