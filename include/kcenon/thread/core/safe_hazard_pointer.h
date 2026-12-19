// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2021-2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file safe_hazard_pointer.h
 * @brief Thread-local hazard pointer with explicit memory ordering for safe reclamation.
 *
 * @see hazard_pointer For the basic implementation
 */

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace kcenon::thread {

/**
 * @brief Thread-local hazard pointer record with explicit memory ordering
 *
 * Each thread maintains a small array of hazard pointers.
 *
 * Ordering contract. A hazard pointer only protects an object if the scan in
 * safe_hazard_pointer_domain cannot miss it. That needs a store-load ordering
 * on both sides, which release/acquire does not give (it allows the
 * store-buffering outcome where each side reads the other's old value):
 *
 * - protector:  store the slot (protect), then re-read the shared pointer
 * - reclaimer:  unlink the object from the shared pointer, then read the slots
 *
 * All four operations must be memory_order_seq_cst. protect(), get() and
 * contains() are seq_cst here; the caller must use seq_cst for the re-read
 * that validates the protection and for the store or compare-exchange that
 * unlinks the object. With that, a validation that still saw the object
 * precedes the unlink in the single total order, so the slot store precedes
 * the scan and the scan sees it.
 */
class alignas(64) safe_hazard_pointer_record {
public:
    static constexpr size_t MAX_HAZARD_POINTERS = 2;

    safe_hazard_pointer_record() {
        for (auto& hp : hazard_pointers_) {
            hp.store(nullptr, std::memory_order_relaxed);
        }
        next.store(nullptr, std::memory_order_relaxed);
        active.store(false, std::memory_order_relaxed);
        reserved.store(false, std::memory_order_relaxed);
    }

    /**
     * @brief Protect a pointer from reclamation
     * @param p Pointer to protect
     * @param slot Slot index (0 or 1)
     *
     * Uses memory_order_seq_cst so that the store is ordered before the
     * caller's seq_cst re-read of the shared pointer (see the ordering
     * contract on this class). The object is protected only after that
     * re-read still returns @p p.
     */
    void protect(void* p, size_t slot = 0) noexcept {
        assert(slot < MAX_HAZARD_POINTERS);
        hazard_pointers_[slot].store(p, std::memory_order_seq_cst);
    }

    /**
     * @brief Clear hazard pointer protection
     * @param slot Slot index
     *
     * Uses memory_order_release to ensure the clear is visible
     * before any subsequent operations.
     */
    void clear(size_t slot = 0) noexcept {
        assert(slot < MAX_HAZARD_POINTERS);
        hazard_pointers_[slot].store(nullptr, std::memory_order_release);
    }

    /**
     * @brief Check if a pointer is protected by this record
     * @param p Pointer to check
     * @return true if protected
     *
     * Uses memory_order_seq_cst, like get(), so that it can be used by a
     * reclaimer after it has unlinked the object.
     */
    [[nodiscard]] bool contains(void* p) const noexcept {
        for (const auto& hp : hazard_pointers_) {
            if (hp.load(std::memory_order_seq_cst) == p) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Get protected pointer at slot
     * @param slot Slot index
     * @return Protected pointer or nullptr
     *
     * Uses memory_order_seq_cst: the reclamation scan reads the slots through
     * this function and must be ordered after the unlink of the object.
     */
    [[nodiscard]] void* get(size_t slot = 0) const noexcept {
        assert(slot < MAX_HAZARD_POINTERS);
        return hazard_pointers_[slot].load(std::memory_order_seq_cst);
    }

    // Linked list for global registry
    std::atomic<safe_hazard_pointer_record*> next{nullptr};
    /// A guard holds this record
    std::atomic<bool> active{false};
    /// A thread keeps this record for its own guards (see
    /// safe_hazard_pointer_domain); other threads do not acquire it
    std::atomic<bool> reserved{false};

private:
    std::array<std::atomic<void*>, MAX_HAZARD_POINTERS> hazard_pointers_;
};

/**
 * @brief Global Hazard Pointer Domain Manager
 *
 * Owns the hazard pointer records of all threads and reclaims retired
 * objects. Reclamation is safe when callers follow the ordering contract
 * documented on safe_hazard_pointer_record.
 *
 * Per-thread state. Each thread keeps, in a thread-local cache,
 * - the records it has reserved, so that acquire() does not walk the global
 *   record list, and
 * - the objects it has retired, so that retire() takes no lock.
 *
 * A retired object is reclaimed by the thread that retired it, during one of
 * its later retire() or collect() calls. When a thread exits, the objects it
 * has not reclaimed are handed to the domain and are reclaimed by whichever
 * thread collects next.
 *
 * acquire(), release() and retire() are lock-free, except that retire()
 * takes a mutex when the calling thread is already running its thread-local
 * destructors.
 */
class safe_hazard_pointer_domain {
public:
    using retire_callback = std::function<void(void*)>;

    /**
     * @brief Reclaims a retired object
     * @param object The pointer that was retired
     * @param context The pointer held by the context passed to retire()
     *
     * Must not throw. May call retire().
     */
    using reclaim_function = void (*)(void* object, void* context);

    /**
     * @brief Get singleton instance
     */
    static safe_hazard_pointer_domain& instance() {
        static safe_hazard_pointer_domain domain;
        return domain;
    }

    /**
     * @brief Acquire a hazard pointer record for current thread
     * @return Pointer to acquired record
     *
     * Uses one of the records reserved for the calling thread when one is
     * free, which is a single uncontended compare-exchange. Falls back to
     * the global record list when the thread holds more guards at once than
     * it has reserved records, or while it runs its thread-local destructors.
     */
    safe_hazard_pointer_record* acquire() {
        if (thread_cache* cache = local_cache()) {
            for (auto& record : cache->records) {
                if (record == nullptr) {
                    record = reserve_record();
                }
                // The flag is atomic although the record is reserved: a guard
                // may be moved to and released by another thread.
                bool expected = false;
                if (record->active.compare_exchange_strong(
                        expected, true,
                        std::memory_order_acq_rel,
                        std::memory_order_relaxed)) {
                    return record;
                }
            }
        }
        return acquire_unreserved();
    }

    /**
     * @brief Release a hazard pointer record
     * @param record Record to release
     *
     * Clears all hazard pointers and marks record as inactive. May be called
     * from a thread other than the one that acquired the record.
     */
    void release(safe_hazard_pointer_record* record) noexcept {
        if (record == nullptr) {
            return;
        }

        record->clear(0);
        record->clear(1);
        record->active.store(false, std::memory_order_release);
    }

    /**
     * @brief Retire a pointer for later reclamation
     * @param p Pointer to retire
     * @param reclaim Function that reclaims the object
     * @param context Kept alive until the object is reclaimed; its pointer
     *        is passed to @p reclaim
     *
     * Does not allocate, apart from the growth of the thread's retired list.
     * Triggers a collection of the calling thread's retired objects when
     * their number reaches the threshold.
     *
     * The domain takes over the object: retiring an address again before it
     * has been reclaimed runs @p reclaim twice, like a double delete.
     */
    void retire(void* p, reclaim_function reclaim, std::shared_ptr<void> context = nullptr) {
        if (p == nullptr || reclaim == nullptr) {
            return;
        }

        retired_entry entry{p, reclaim, std::move(context), nullptr};
        retired_stripes_[local_stripe_index()].count.fetch_add(1, std::memory_order_relaxed);

        thread_cache* cache = local_cache();
        if (cache == nullptr) {
            // The thread's cache is gone: retire() was called from a
            // destructor that runs during thread exit.
            std::lock_guard<std::mutex> lock(orphan_mutex_);
            orphans_.push_back(std::move(entry));
            orphan_count_.store(orphans_.size(), std::memory_order_relaxed);
            return;
        }

        cache->retired.push_back(std::move(entry));
        if (cache->retired.size() >= collect_threshold()) {
            collect_local(*cache, false);
        }
    }

    /**
     * @brief Retire a pointer with a std::function deleter
     * @param p Pointer to retire
     * @param deleter Deletion callback
     *
     * Allocates to store the callback. Prefer the overload that takes a
     * reclaim_function on a hot path.
     */
    void retire(void* p, retire_callback deleter) {
        if (p == nullptr) {
            return;
        }

        auto callback = std::make_shared<retire_callback>(std::move(deleter));
        retire(
            p,
            [](void* object, void* context) {
                auto& stored = *static_cast<retire_callback*>(context);
                if (stored) {
                    stored(object);
                }
            },
            std::move(callback));
    }

    using context_pin_function = std::shared_ptr<void> (*)(void* pin_arg);

    /**
     * @brief Retire a pointer with a per-thread pinned context
     * @param p Pointer to retire
     * @param reclaim Function that reclaims the object
     * @param raw_context Raw context pointer passed to @p reclaim
     * @param pin_fn Callback producing a shared_ptr to keep @p raw_context alive,
     *        invoked only when @p raw_context is not already pinned by this thread
     * @param pin_arg Argument passed to @p pin_fn
     *
     * Avoids copying a shared_ptr on every retire call when multiple objects
     * share the same context on a thread.
     */
    void retire_pinned(void* p,
                       reclaim_function reclaim,
                       void* raw_context,
                       context_pin_function pin_fn,
                       void* pin_arg) {
        if (p == nullptr || reclaim == nullptr) {
            return;
        }

        thread_cache* cache = local_cache();
        if (cache == nullptr) {
            std::shared_ptr<void> ctx = (pin_fn != nullptr) ? pin_fn(pin_arg) : nullptr;
            retired_entry entry{p, reclaim, std::move(ctx), nullptr};
            retired_stripes_[local_stripe_index()].count.fetch_add(1, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(orphan_mutex_);
            orphans_.push_back(std::move(entry));
            orphan_count_.store(orphans_.size(), std::memory_order_relaxed);
            return;
        }

        if (raw_context != nullptr && pin_fn != nullptr) {
            bool found = false;
            for (auto& pinned : cache->pinned) {
                if (pinned.raw == raw_context) {
                    ++pinned.count;
                    found = true;
                    break;
                }
            }
            if (!found) {
                cache->pinned.push_back(
                    thread_cache::pinned_context{raw_context, pin_fn(pin_arg), 1});
            }
        }

        retired_entry entry{p, reclaim, nullptr, raw_context};
        retired_stripes_[local_stripe_index()].count.fetch_add(1, std::memory_order_relaxed);
        cache->retired.push_back(std::move(entry));
        if (cache->retired.size() >= collect_threshold()) {
            collect_local(*cache, false);
        }
    }

    /**
     * @brief Collect reclaimable objects
     *
     * Scans all hazard pointers and reclaims the unprotected objects among
     * those retired by the calling thread and those left behind by threads
     * that have exited. Objects retired by other running threads are not
     * visible here.
     */
    void collect() {
        if (thread_cache* cache = local_cache()) {
            collect_local(*cache, true);
            return;
        }

        // Called during thread exit: work on the orphans only.
        thread_cache temporary;
        collect_local(temporary, true);
        abandon(temporary);
    }

    /**
     * @brief Get the number of retired objects that are not reclaimed yet
     *
     * Counts all threads. The value is a snapshot and may be stale.
     */
    [[nodiscard]] size_t retired_count() const noexcept {
        std::ptrdiff_t total = 0;
        for (const auto& stripe : retired_stripes_) {
            total += stripe.count.load(std::memory_order_relaxed);
        }
        return total > 0 ? static_cast<size_t>(total) : 0;
    }

    /**
     * @brief Get the number of records currently held by a guard
     *
     * Walks the record list; meant for diagnostics and tests.
     */
    [[nodiscard]] size_t active_count() const noexcept {
        size_t count = 0;
        for (auto* p = head_.load(std::memory_order_acquire); p != nullptr;
             p = p->next.load(std::memory_order_acquire)) {
            if (p->active.load(std::memory_order_relaxed)) {
                ++count;
            }
        }
        return count;
    }

    /**
     * @brief Get the number of records created so far
     *
     * Records are reused and never freed before the domain is destroyed, so
     * this grows only when more records are in use at once than ever before.
     */
    [[nodiscard]] size_t record_count() const noexcept {
        return record_count_.load(std::memory_order_relaxed);
    }

private:
    /// Records a thread reserves; covers the two guards of a queue dequeue.
    static constexpr size_t RESERVED_RECORDS_PER_THREAD = 2;

    struct retired_entry {
        void* object;
        reclaim_function reclaim;
        std::shared_ptr<void> context;
        void* raw_context{nullptr};
    };

    /**
     * @brief State of one thread, reached through local_cache()
     */
    struct thread_cache {
        struct pinned_context {
            void* raw{nullptr};
            std::shared_ptr<void> owner;
            std::size_t count{0};
        };

        std::array<safe_hazard_pointer_record*, RESERVED_RECORDS_PER_THREAD> records{};
        std::vector<retired_entry> retired;
        std::vector<retired_entry> scanning;  ///< entries taken out by a collection
        std::vector<void*> hazards;           ///< scratch for the hazard snapshot
        std::vector<pinned_context> pinned;   ///< contexts pinned across retired entries
        bool collecting{false};
    };

    /**
     * @brief Where a thread finds its cache
     *
     * Trivially destructible, so it stays readable while and after the
     * thread's other thread-local objects are destroyed.
     */
    struct thread_slot {
        thread_cache* cache{nullptr};
        size_t stripe_index{0};
        bool stripe_assigned{false};
        bool destroyed{false};
    };

    static thread_slot& local_slot() noexcept {
        static thread_local thread_slot slot;
        return slot;
    }

    static size_t local_stripe_index() noexcept {
        static std::atomic<size_t> next_stripe{0};
        thread_slot& slot = local_slot();
        if (!slot.stripe_assigned) {
            slot.stripe_index =
                next_stripe.fetch_add(1, std::memory_order_relaxed) & (kRetiredStripes - 1);
            slot.stripe_assigned = true;
        }
        return slot.stripe_index;
    }

    /// Set when the singleton is destroyed; trivially destructible.
    static std::atomic<bool>& domain_destroyed() noexcept {
        static std::atomic<bool> destroyed{false};
        return destroyed;
    }

    /// Hands the thread's state back to the domain when the thread exits.
    struct thread_cache_owner {
        thread_cache cache;

        ~thread_cache_owner() {
            thread_slot& slot = local_slot();
            slot.cache = nullptr;
            slot.destroyed = true;

            // A thread that outlives the singleton has nobody to hand to.
            if (!domain_destroyed().load(std::memory_order_acquire)) {
                instance().abandon(cache);
            }
        }
    };

    /**
     * @brief The calling thread's cache, or nullptr once it is destroyed
     */
    static thread_cache* local_cache() {
        thread_slot& slot = local_slot();
        if (slot.cache != nullptr) {
            return slot.cache;
        }
        if (slot.destroyed) {
            return nullptr;
        }

        static thread_local thread_cache_owner owner;
        slot.cache = &owner.cache;
        return slot.cache;
    }

    safe_hazard_pointer_domain() = default;

    ~safe_hazard_pointer_domain() {
        // Force reclaim what exited threads left behind. A reclaim function
        // may retire again, so take the list out before running them.
        while (true) {
            std::vector<retired_entry> remaining;
            {
                std::lock_guard<std::mutex> lock(orphan_mutex_);
                remaining.swap(orphans_);
            }
            if (remaining.empty()) {
                break;
            }
            for (auto& entry : remaining) {
                entry.reclaim(entry.object, entry.context.get());
            }
        }

        // Delete all records
        auto* p = head_.load(std::memory_order_relaxed);
        while (p != nullptr) {
            auto* next = p->next.load(std::memory_order_relaxed);
            delete p;
            p = next;
        }

        domain_destroyed().store(true, std::memory_order_release);
    }

    // Prevent copying
    safe_hazard_pointer_domain(const safe_hazard_pointer_domain&) = delete;
    safe_hazard_pointer_domain& operator=(const safe_hazard_pointer_domain&) = delete;

    /**
     * @brief Add a new record to the global list (lock-free)
     */
    void link_record(safe_hazard_pointer_record* record) {
        safe_hazard_pointer_record* old_head = head_.load(std::memory_order_relaxed);
        do {
            record->next.store(old_head, std::memory_order_relaxed);
        } while (!head_.compare_exchange_weak(
            old_head, record,
            std::memory_order_release,
            std::memory_order_relaxed));

        record_count_.fetch_add(1, std::memory_order_relaxed);
    }

    /**
     * @brief Reserve a record for the calling thread
     *
     * Reuses a record that no thread has reserved and no guard holds, for
     * example one left by a thread that has exited, or creates one.
     */
    safe_hazard_pointer_record* reserve_record() {
        for (auto* p = head_.load(std::memory_order_acquire); p != nullptr;
             p = p->next.load(std::memory_order_acquire)) {
            bool expected = false;
            if (!p->reserved.compare_exchange_strong(
                    expected, true,
                    std::memory_order_acq_rel,
                    std::memory_order_relaxed)) {
                continue;
            }
            if (!p->active.load(std::memory_order_acquire)) {
                return p;
            }
            // Still held by a guard: leave it to that guard.
            p->reserved.store(false, std::memory_order_release);
        }

        auto* record = new safe_hazard_pointer_record();
        record->reserved.store(true, std::memory_order_relaxed);
        link_record(record);
        return record;
    }

    /**
     * @brief Acquire a record that no thread has reserved
     */
    safe_hazard_pointer_record* acquire_unreserved() {
        for (auto* p = head_.load(std::memory_order_acquire); p != nullptr;
             p = p->next.load(std::memory_order_acquire)) {
            if (p->reserved.load(std::memory_order_acquire)) {
                continue;
            }
            bool expected = false;
            if (!p->active.compare_exchange_strong(
                    expected, true,
                    std::memory_order_acq_rel,
                    std::memory_order_relaxed)) {
                continue;
            }
            if (p->reserved.load(std::memory_order_acquire)) {
                // A thread reserved it in the meantime: give it back.
                p->active.store(false, std::memory_order_release);
                continue;
            }
            // Clear hazard pointers immediately after acquiring to avoid
            // stale pointers from previous use affecting a collection
            p->clear(0);
            p->clear(1);
            return p;
        }

        // Create new record (constructor already clears hazard pointers)
        auto* record = new safe_hazard_pointer_record();
        record->active.store(true, std::memory_order_relaxed);
        link_record(record);
        return record;
    }

    /**
     * @brief Take back the state of a thread that exits
     *
     * Reclaim functions are not run here: they would run while the thread's
     * thread-local objects are being destroyed.
     */
    void abandon(thread_cache& cache) {
        for (auto& record : cache.records) {
            if (record != nullptr) {
                record->reserved.store(false, std::memory_order_release);
                record = nullptr;
            }
        }

        if (cache.retired.empty()) {
            cache.pinned.clear();
            return;
        }

        std::lock_guard<std::mutex> lock(orphan_mutex_);
        for (auto& entry : cache.retired) {
            if (entry.raw_context != nullptr && !entry.context) {
                for (const auto& pinned : cache.pinned) {
                    if (pinned.raw == entry.raw_context) {
                        entry.context = pinned.owner;
                        break;
                    }
                }
                entry.raw_context = nullptr;
            }
            orphans_.push_back(std::move(entry));
        }
        cache.retired.clear();
        cache.pinned.clear();
        orphan_count_.store(orphans_.size(), std::memory_order_relaxed);
    }

    /**
     * @brief Move the objects left by exited threads into @p entries
     * @param wait Block for the orphan list instead of skipping it when
     *        another thread holds it
     */
    void adopt_orphans(std::vector<retired_entry>& entries, bool wait) {
        if (orphan_count_.load(std::memory_order_relaxed) == 0) {
            return;
        }

        std::unique_lock<std::mutex> lock(orphan_mutex_, std::defer_lock);
        if (wait) {
            lock.lock();
        } else if (!lock.try_lock()) {
            return;
        }

        for (auto& entry : orphans_) {
            entries.push_back(std::move(entry));
        }
        orphans_.clear();
        orphan_count_.store(0, std::memory_order_relaxed);
    }

    /**
     * @brief Reclaim the unprotected objects of one thread
     * @param wait_for_orphans See adopt_orphans()
     *
     * The entries are taken out of the retired list before any reclaim
     * function runs, so a reclaim function may call retire(); what it retires
     * is handled by a later collection.
     */
    void collect_local(thread_cache& cache, bool wait_for_orphans) {
        if (cache.collecting) {
            return;  // called from a reclaim function
        }
        cache.collecting = true;
        struct reset_flag {
            bool& flag;
            ~reset_flag() { flag = false; }
        } reset{cache.collecting};

        cache.scanning.clear();
        cache.scanning.swap(cache.retired);
        adopt_orphans(cache.scanning, wait_for_orphans);
        if (cache.scanning.empty()) {
            return;
        }

        // Gather all currently protected pointers, after the objects above
        // were retired. Check ALL records whatever their flags say: only the
        // slot values decide whether an object is protected.
        cache.hazards.clear();
        for (auto* p = head_.load(std::memory_order_acquire); p != nullptr;
             p = p->next.load(std::memory_order_acquire)) {
            for (size_t i = 0; i < safe_hazard_pointer_record::MAX_HAZARD_POINTERS; ++i) {
                void* hp = p->get(i);
                if (hp != nullptr) {
                    cache.hazards.push_back(hp);
                }
            }
        }
        std::sort(cache.hazards.begin(), cache.hazards.end());

        size_t reclaimed = 0;
        for (auto& entry : cache.scanning) {
            if (std::binary_search(cache.hazards.begin(), cache.hazards.end(), entry.object)) {
                cache.retired.push_back(std::move(entry));  // still protected
            } else {
                void* ctx = entry.context ? entry.context.get() : entry.raw_context;
                entry.reclaim(entry.object, ctx);
                if (entry.raw_context != nullptr && !entry.context) {
                    for (std::size_t idx = 0; idx < cache.pinned.size(); ++idx) {
                        if (cache.pinned[idx].raw == entry.raw_context) {
                            if (--cache.pinned[idx].count == 0) {
                                cache.pinned[idx] = std::move(cache.pinned.back());
                                cache.pinned.pop_back();
                            }
                            break;
                        }
                    }
                }
                ++reclaimed;
            }
        }
        cache.scanning.clear();

        if (reclaimed > 0) {
            retired_stripes_[local_stripe_index()].count.fetch_sub(
                static_cast<std::ptrdiff_t>(reclaimed), std::memory_order_relaxed);
        }
    }

    /**
     * @brief Number of retired objects at which a thread collects
     *
     * At least twice the number of hazard pointers that can exist, so that
     * every collection reclaims at least half of the thread's list.
     */
    [[nodiscard]] size_t collect_threshold() const noexcept {
        static constexpr size_t BASE_THRESHOLD = 64;

        size_t hazard_pointers = record_count_.load(std::memory_order_relaxed) *
                                 safe_hazard_pointer_record::MAX_HAZARD_POINTERS;
        return std::max(BASE_THRESHOLD, 2 * hazard_pointers);
    }

    static constexpr size_t kRetiredStripes = 32;
    struct alignas(64) padded_retired_counter {
        std::atomic<std::ptrdiff_t> count{0};
    };

    std::atomic<safe_hazard_pointer_record*> head_{nullptr};
    std::atomic<size_t> record_count_{0};
    alignas(64) std::array<padded_retired_counter, kRetiredStripes> retired_stripes_{};

    // Retired objects of threads that have exited
    std::mutex orphan_mutex_;
    std::vector<retired_entry> orphans_;
    std::atomic<size_t> orphan_count_{0};
};

/**
 * @brief RAII-style Hazard Pointer Guard
 *
 * Automatically acquires and releases hazard pointer record.
 * Use this for exception-safe hazard pointer management.
 *
 * Publishing a pointer does not protect it by itself: the caller must
 * re-read the shared pointer with memory_order_seq_cst and retry if it
 * changed (see the ordering contract on safe_hazard_pointer_record).
 *
 * @example
 * ```cpp
 * safe_hazard_guard guard;
 * Node* node;
 * do {
 *     node = head.load(std::memory_order_seq_cst);
 *     guard.protect(node);
 * } while (node != head.load(std::memory_order_seq_cst));
 * // node is safe to use until the guard is cleared or destroyed
 * ```
 */
class safe_hazard_guard {
public:
    /**
     * @brief Construct guard, optionally protecting a pointer
     * @param p Pointer to protect (optional)
     * @param slot Slot index (0 or 1)
     */
    explicit safe_hazard_guard(void* p = nullptr, size_t slot = 0)
        : record_(safe_hazard_pointer_domain::instance().acquire())
        , slot_(slot) {
        if (p != nullptr) {
            record_->protect(p, slot_);
        }
    }

    /**
     * @brief Destructor - releases the record
     */
    ~safe_hazard_guard() {
        if (record_ != nullptr) {
            safe_hazard_pointer_domain::instance().release(record_);
        }
    }

    // Non-copyable
    safe_hazard_guard(const safe_hazard_guard&) = delete;
    safe_hazard_guard& operator=(const safe_hazard_guard&) = delete;

    // Movable
    safe_hazard_guard(safe_hazard_guard&& other) noexcept
        : record_(other.record_)
        , slot_(other.slot_) {
        other.record_ = nullptr;
    }

    safe_hazard_guard& operator=(safe_hazard_guard&& other) noexcept {
        if (this != &other) {
            if (record_ != nullptr) {
                safe_hazard_pointer_domain::instance().release(record_);
            }
            record_ = other.record_;
            slot_ = other.slot_;
            other.record_ = nullptr;
        }
        return *this;
    }

    /**
     * @brief Protect a pointer
     * @param p Pointer to protect
     */
    void protect(void* p) noexcept {
        if (record_ != nullptr) {
            record_->protect(p, slot_);
        }
    }

    /**
     * @brief Protect a pointer at a specific slot on this guard's record
     */
    void protect_slot(size_t slot, void* p) noexcept {
        if (record_ != nullptr) {
            record_->protect(p, slot);
        }
    }

    /**
     * @brief Clear protection at a specific slot on this guard's record
     */
    void clear_slot(size_t slot) noexcept {
        if (record_ != nullptr) {
            record_->clear(slot);
        }
    }

    /**
     * @brief Get protected pointer at a specific slot
     */
    [[nodiscard]] void* get_slot(size_t slot) const noexcept {
        return record_ != nullptr ? record_->get(slot) : nullptr;
    }

    /**
     * @brief Clear protection
     */
    void clear() noexcept {
        if (record_ != nullptr) {
            record_->clear(slot_);
        }
    }

    /**
     * @brief Get protected pointer
     */
    [[nodiscard]] void* get() const noexcept {
        return record_ != nullptr ? record_->get(slot_) : nullptr;
    }

    /**
     * @brief Check if valid
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return record_ != nullptr;
    }

private:
    safe_hazard_pointer_record* record_;
    size_t slot_;
};

/**
 * @brief Retire a pointer for safe deletion
 *
 * @tparam T Object type
 * @param p Pointer to retire
 *
 * The object will be deleted when no hazard pointers protect it.
 *
 * The store or compare-exchange that unlinks the object must be
 * memory_order_seq_cst (the default for exchange()).
 *
 * @example
 * ```cpp
 * Node* old_node = head.exchange(new_node);
 * safe_retire_hazard(old_node);  // Will be deleted when safe
 * ```
 */
template<typename T>
void safe_retire_hazard(T* p) {
    if (p == nullptr) {
        return;
    }
    safe_hazard_pointer_domain::instance().retire(
        p,
        [](void* ptr, void* /*context*/) { delete static_cast<T*>(ptr); }
    );
}

/**
 * @brief Typed hazard pointer domain
 *
 * @tparam T Type of objects managed
 *
 * Provides type-safe retire and reclaim operations.
 */
template<typename T>
class typed_safe_hazard_domain {
public:
    static typed_safe_hazard_domain& instance() {
        static typed_safe_hazard_domain domain;
        return domain;
    }

    void retire(T* p) {
        safe_retire_hazard(p);
    }

    void collect() {
        safe_hazard_pointer_domain::instance().collect();
    }

private:
    typed_safe_hazard_domain() = default;
};

}  // namespace kcenon::thread
