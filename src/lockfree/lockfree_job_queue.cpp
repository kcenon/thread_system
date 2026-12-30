// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/lockfree/lockfree_job_queue.h>

#include <algorithm>
#include <chrono>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#elif defined(_MSC_VER) && defined(_M_ARM64)
#include <intrin.h>
#endif

namespace kcenon::thread::detail {

namespace {

// Exponential backoff for CAS retry loops.
// Phase 1 (retry < 16): CPU pause/yield hint
// Phase 2 (retry < 64): thread yield to let other threads progress
// Phase 3 (retry >= 64): short sleep with exponential increase (capped at ~1ms)
inline void backoff(int retry) {
    if (retry < 16) {
#if defined(__x86_64__) || defined(_M_X64)
        _mm_pause();
#elif defined(_MSC_VER) && defined(_M_ARM64)
        __yield();
#elif defined(__aarch64__) || defined(_M_ARM64)
        asm volatile("yield");
#else
        std::this_thread::yield();
#endif
    } else if (retry < 64) {
        std::this_thread::yield();
    } else {
        std::this_thread::sleep_for(
            std::chrono::microseconds(1 << std::min(retry - 64, 10)));
    }
}

}  // namespace

// Constructor: Initialize with a single empty segment
lockfree_job_queue::lockfree_job_queue()
    : pool_(std::make_shared<segment_pool>()) {
    segment* initial = new segment();
    head_segment_.store(initial, std::memory_order_relaxed);
    tail_segment_.store(initial, std::memory_order_relaxed);
}

// Destructor: Drain queue and retire remaining segments safely
lockfree_job_queue::~lockfree_job_queue() {
    while (true) {
        auto result = dequeue();
        if (result.is_err()) {
            if (result.error().code == static_cast<int>(error_code::queue_busy)) {
                continue;
            }
            break;
        }
    }

    segment* current = head_segment_.load(std::memory_order_seq_cst);
    while (current) {
        segment* next = current->next.load(std::memory_order_relaxed);
        retire_segment(current);
        current = next;
    }
}

// Enqueue operation (Segmented FAAArrayQueue with Safe Hazard Pointers)
auto lockfree_job_queue::enqueue(std::unique_ptr<job>&& job_ptr, int max_retries) -> common::VoidResult {
    if (!job_ptr) {
        return common::error_info{
            static_cast<int>(error_code::invalid_argument),
            "Cannot enqueue null job",
            "thread_system"
        };
    }

    if (max_retries <= 0) {
        return common::error_info{
            static_cast<int>(error_code::queue_busy),
            "Queue is busy, retry later",
            "thread_system"
        };
    }

    safe_hazard_guard hp;

    for (int retry = 0; retry < max_retries; ++retry) {
        segment* tail = tail_segment_.load(std::memory_order_seq_cst);
        hp.protect_slot(0, tail);

        if (tail != tail_segment_.load(std::memory_order_seq_cst)) {
            backoff(retry);
            continue;
        }

        if (tail->enqueue_pos.load(std::memory_order_relaxed) < kSegmentCapacity) {
            const std::size_t idx = tail->enqueue_pos.fetch_add(1, std::memory_order_acq_rel);
            if (idx < kSegmentCapacity) {
                std::uintptr_t expected = kEmpty;
                const std::uintptr_t desired = reinterpret_cast<std::uintptr_t>(job_ptr.get());
                if (tail->slots[slot_index(idx)].compare_exchange_strong(
                        expected, desired,
                        std::memory_order_release,
                        std::memory_order_relaxed)) {
                    (void)job_ptr.release();
                    size_stripes_[size_stripe_index()].count.fetch_add(1, std::memory_order_relaxed);
                    return common::ok();
                }
                // Slot was poisoned with kTaken by an eager consumer; retry next slot cleanly.
                continue;
            }
        }

        // Segment is full; verify tail didn't advance before linking a successor.
        if (tail != tail_segment_.load(std::memory_order_seq_cst)) {
            continue;
        }

        segment* next = tail->next.load(std::memory_order_acquire);
        if (next == nullptr) {
            segment* new_seg = pool_->acquire(hp);
            new_seg->slots[slot_index(0)].store(
                reinterpret_cast<std::uintptr_t>(job_ptr.get()),
                std::memory_order_relaxed);
            new_seg->enqueue_pos.store(1, std::memory_order_relaxed);

            segment* exp_next = nullptr;
            if (tail->next.compare_exchange_strong(
                    exp_next, new_seg,
                    std::memory_order_release,
                    std::memory_order_acquire)) {
                (void)job_ptr.release();
                tail_segment_.compare_exchange_strong(
                    tail, new_seg,
                    std::memory_order_seq_cst,
                    std::memory_order_relaxed);
                size_stripes_[size_stripe_index()].count.fetch_add(1, std::memory_order_relaxed);
                return common::ok();
            }

            // Lost the segment link race: scrub slot 0 and retire through HP domain
            // (segment_pool::acquire() skips protected pointers on the free list).
            new_seg->slots[slot_index(0)].store(kEmpty, std::memory_order_relaxed);
            new_seg->enqueue_pos.store(0, std::memory_order_relaxed);
            retire_segment(new_seg);

            if (exp_next != nullptr) {
                tail_segment_.compare_exchange_strong(
                    tail, exp_next,
                    std::memory_order_seq_cst,
                    std::memory_order_relaxed);
            }
            backoff(retry);
        } else {
            tail_segment_.compare_exchange_strong(
                tail, next,
                std::memory_order_seq_cst,
                std::memory_order_relaxed);
        }
    }

    return common::error_info{
        static_cast<int>(error_code::queue_busy),
        "Queue is busy, retry later",
        "thread_system"
    };
}

// Dequeue operation (Segmented FAAArrayQueue with Safe Hazard Pointers)
auto lockfree_job_queue::dequeue() -> common::Result<std::unique_ptr<job>> {
    safe_hazard_guard hp;
    return dequeue_with_guard(hp);
}

auto lockfree_job_queue::dequeue_with_guard(safe_hazard_guard& hp)
    -> common::Result<std::unique_ptr<job>> {
    constexpr int max_retries = 10000;

    auto advance_head_or_empty = [&](segment* head) -> bool {
        segment* next = head->next.load(std::memory_order_acquire);
        if (next == nullptr) {
            return false;
        }
        // Advance tail_segment_ before retiring head so tail_segment_ never points
        // at a retired segment.
        segment* tail = tail_segment_.load(std::memory_order_seq_cst);
        if (tail == head) {
            tail_segment_.compare_exchange_strong(
                tail, next,
                std::memory_order_seq_cst,
                std::memory_order_relaxed);
        }
        if (head_segment_.compare_exchange_strong(
                head, next,
                std::memory_order_seq_cst,
                std::memory_order_relaxed)) {
            retire_segment(head);
        }
        return true;
    };

    for (int retry = 0; retry < max_retries; ++retry) {
        segment* head = head_segment_.load(std::memory_order_seq_cst);
        hp.protect_slot(0, head);

        if (head != head_segment_.load(std::memory_order_seq_cst)) {
            backoff(retry);
            continue;
        }

        const std::size_t deq = head->dequeue_pos.load(std::memory_order_acquire);
        if (deq >= kSegmentCapacity) {
            if (!advance_head_or_empty(head)) {
                return common::error_info{
                    static_cast<int>(error_code::queue_empty),
                    "Queue is empty",
                    "thread_system"
                };
            }
            continue;
        }

        const std::size_t enq = head->enqueue_pos.load(std::memory_order_acquire);
        if (deq >= enq && head->next.load(std::memory_order_acquire) == nullptr) {
            return common::error_info{
                static_cast<int>(error_code::queue_empty),
                "Queue is empty",
                "thread_system"
            };
        }

        const std::size_t idx = head->dequeue_pos.fetch_add(1, std::memory_order_acq_rel);
        if (idx >= kSegmentCapacity) {
            if (!advance_head_or_empty(head)) {
                return common::error_info{
                    static_cast<int>(error_code::queue_empty),
                    "Queue is empty",
                    "thread_system"
                };
            }
            continue;
        }

        auto& slot = head->slots[slot_index(idx)];
        std::uintptr_t val = slot.load(std::memory_order_acquire);
        if (val == kEmpty) {
            val = slot.exchange(kTaken, std::memory_order_acq_rel);
        }
        if (val != kEmpty) {
            size_stripes_[size_stripe_index()].count.fetch_sub(1, std::memory_order_relaxed);
            return std::unique_ptr<job>(reinterpret_cast<job*>(val));
        }

        if (retry >= 8) {
            backoff(retry - 8);
        }
    }

    return common::error_info{
        static_cast<int>(error_code::queue_busy),
        "Queue is busy, retry later",
        "thread_system"
    };
}

auto lockfree_job_queue::dequeue_batch_into(
    std::vector<std::unique_ptr<job>>& out,
    std::size_t max_batch,
    std::size_t worker_count) -> std::size_t {
    if (max_batch == 0) {
        return 0;
    }

    safe_hazard_guard hp;

    auto advance_head_or_empty = [&](segment* head) -> bool {
        segment* next = head->next.load(std::memory_order_acquire);
        if (next == nullptr) {
            return false;
        }
        segment* tail = tail_segment_.load(std::memory_order_seq_cst);
        if (tail == head) {
            tail_segment_.compare_exchange_strong(
                tail, next,
                std::memory_order_seq_cst,
                std::memory_order_relaxed);
        }
        if (head_segment_.compare_exchange_strong(
                head, next,
                std::memory_order_seq_cst,
                std::memory_order_relaxed)) {
            retire_segment(head);
        }
        return true;
    };

    constexpr int kMaxAttempts = 64;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        segment* head = head_segment_.load(std::memory_order_seq_cst);
        hp.protect_slot(0, head);

        if (head != head_segment_.load(std::memory_order_seq_cst)) {
            continue;
        }

        const std::size_t deq = head->dequeue_pos.load(std::memory_order_acquire);
        segment* next = head->next.load(std::memory_order_acquire);
        if (deq >= kSegmentCapacity) {
            if (!advance_head_or_empty(head)) {
                return 0;
            }
            continue;
        }

        const std::size_t enq = head->enqueue_pos.load(std::memory_order_acquire);
        if (deq >= enq) {
            if (next == nullptr) {
                return 0;
            }
            if (!advance_head_or_empty(head)) {
                return 0;
            }
            continue;
        }

        const std::size_t avail = std::min(enq, kSegmentCapacity) - deq;
        if (avail == 0) {
            if (next == nullptr || !advance_head_or_empty(head)) {
                return 0;
            }
            continue;
        }

        std::size_t target = max_batch;
        if (worker_count > 1 && next == nullptr) {
            target = (avail <= worker_count)
                ? 1
                : std::min(max_batch, std::max<std::size_t>(1, avail / worker_count));
        }
        const std::size_t claim = std::min({target, avail, kSegmentCapacity - deq});
        if (claim == 0) {
            return 0;
        }

        const std::size_t start = head->dequeue_pos.fetch_add(claim, std::memory_order_acq_rel);
        if (start >= kSegmentCapacity) {
            if (!advance_head_or_empty(head)) {
                return 0;
            }
            continue;
        }

        const std::size_t end = std::min(start + claim, kSegmentCapacity);
        std::size_t extracted = 0;
        for (std::size_t idx = start; idx < end; ++idx) {
            auto& slot = head->slots[slot_index(idx)];
            std::uintptr_t val = slot.load(std::memory_order_acquire);
            if (val == kEmpty) {
                val = slot.exchange(kTaken, std::memory_order_acq_rel);
            }
            if (val != kEmpty) {
                out.push_back(std::unique_ptr<job>(reinterpret_cast<job*>(val)));
                ++extracted;
            }
        }

        if (extracted > 0) {
            size_stripes_[size_stripe_index()].count.fetch_sub(
                static_cast<std::ptrdiff_t>(extracted), std::memory_order_relaxed);
            return extracted;
        }

        if (end >= kSegmentCapacity) {
            (void)advance_head_or_empty(head);
        }
    }

    return 0;
}

auto lockfree_job_queue::spin_wait_dequeue(int spin_count, const std::atomic<bool>& stop_flag)
    -> common::Result<std::unique_ptr<job>> {
    safe_hazard_guard hp;

    auto protect_head = [&]() -> segment* {
        while (true) {
            segment* h = head_segment_.load(std::memory_order_seq_cst);
            hp.protect_slot(0, h);
            if (h == head_segment_.load(std::memory_order_seq_cst)) {
                return h;
            }
        }
    };

    segment* head = protect_head();
    for (int i = 0; i < spin_count; ++i) {
        if (stop_flag.load(std::memory_order_acquire)) {
            break;
        }

        segment* cur = head_segment_.load(std::memory_order_relaxed);
        if (cur != head) {
            head = protect_head();
            continue;
        }

        if (head->dequeue_pos.load(std::memory_order_relaxed) <
                head->enqueue_pos.load(std::memory_order_relaxed) ||
            head->next.load(std::memory_order_relaxed) != nullptr) {
            auto res = dequeue_with_guard(hp);
            if (res.is_ok()) {
                return res;
            }
            head = protect_head();
        } else {
            backoff(0);
        }
    }

    return common::error_info{
        static_cast<int>(error_code::queue_empty),
        "Queue is empty",
        "thread_system"
    };
}

// Check if queue is empty
auto lockfree_job_queue::empty() const -> bool {
    safe_hazard_guard hp_head;

    constexpr int MAX_RETRIES = 10;
    for (int retry = 0; retry < MAX_RETRIES; ++retry) {
        segment* head = head_segment_.load(std::memory_order_seq_cst);
        hp_head.protect_slot(0, head);

        if (head != head_segment_.load(std::memory_order_seq_cst)) {
            continue;
        }

        if (head->next.load(std::memory_order_acquire) != nullptr) {
            return false;
        }
        return head->dequeue_pos.load(std::memory_order_acquire) >=
               head->enqueue_pos.load(std::memory_order_acquire);
    }

    segment* head = head_segment_.load(std::memory_order_seq_cst);
    hp_head.protect_slot(0, head);
    if (head->next.load(std::memory_order_acquire) != nullptr) {
        return false;
    }
    return head->dequeue_pos.load(std::memory_order_acquire) >=
           head->enqueue_pos.load(std::memory_order_acquire);
}

// Get approximate size
auto lockfree_job_queue::size() const -> std::size_t {
    std::ptrdiff_t total = 0;
    for (const auto& stripe : size_stripes_) {
        total += stripe.count.load(std::memory_order_relaxed);
    }
    return total > 0 ? static_cast<std::size_t>(total) : 0;
}

// Retire a segment through hazard pointers, recycling via pool on reclamation
void lockfree_job_queue::retire_segment(segment* seg) {
    if (!seg) return;

    safe_hazard_pointer_domain::instance().retire_pinned(
        seg,
        [](void* object, void* context) {
            static_cast<segment_pool*>(context)->release(static_cast<segment*>(object));
        },
        pool_.get(),
        [](void* arg) -> std::shared_ptr<void> {
            return *static_cast<const std::shared_ptr<segment_pool>*>(arg);
        },
        &pool_);
}

}  // namespace kcenon::thread::detail
