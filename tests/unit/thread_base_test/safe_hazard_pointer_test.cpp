// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2021-2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <gtest/gtest.h>

#include "kcenon/thread/core/safe_hazard_pointer.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

using namespace kcenon::thread;

class SafeHazardPointerTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Collect any lingering retired objects from previous tests
        safe_hazard_pointer_domain::instance().collect();
    }

    void TearDown() override {
        safe_hazard_pointer_domain::instance().collect();
    }
};

// TC-001: Basic protect/clear functionality
TEST_F(SafeHazardPointerTest, BasicProtectClear) {
    int value = 42;
    {
        safe_hazard_guard guard(&value);
        EXPECT_EQ(guard.get(), &value);
    }
    // Guard destroyed, protection released
}

// TC-002: Guard protects pointer during scope
TEST_F(SafeHazardPointerTest, GuardProtectsDuringScope) {
    int* ptr = new int(42);
    std::atomic<bool> deleted{false};

    {
        safe_hazard_guard guard(ptr);

        // Retire the pointer
        safe_hazard_pointer_domain::instance().retire(ptr, [&deleted](void* p) {
            deleted = true;
            delete static_cast<int*>(p);
        });

        // Try to collect - should NOT delete while protected
        safe_hazard_pointer_domain::instance().collect();
        EXPECT_FALSE(deleted.load());
    }

    // Guard destroyed, now collection should work
    safe_hazard_pointer_domain::instance().collect();
    EXPECT_TRUE(deleted.load());
}

// TC-003: Multiple guards on different pointers
TEST_F(SafeHazardPointerTest, MultipleGuards) {
    int* ptr1 = new int(1);
    int* ptr2 = new int(2);

    std::atomic<int> delete_count{0};

    {
        safe_hazard_guard guard1(ptr1);
        safe_hazard_guard guard2(ptr2, 1);  // Use slot 1

        safe_hazard_pointer_domain::instance().retire(ptr1, [&delete_count](void* p) {
            delete_count++;
            delete static_cast<int*>(p);
        });

        safe_hazard_pointer_domain::instance().retire(ptr2, [&delete_count](void* p) {
            delete_count++;
            delete static_cast<int*>(p);
        });

        safe_hazard_pointer_domain::instance().collect();
        EXPECT_EQ(delete_count.load(), 0);  // Both protected
    }

    safe_hazard_pointer_domain::instance().collect();
    EXPECT_EQ(delete_count.load(), 2);  // Both deleted
}

// TC-004: Move semantics
TEST_F(SafeHazardPointerTest, MoveSemantics) {
    int value = 42;
    safe_hazard_guard guard1(&value);
    EXPECT_EQ(guard1.get(), &value);

    // Move construct
    safe_hazard_guard guard2(std::move(guard1));
    EXPECT_EQ(guard1.get(), nullptr);
    EXPECT_EQ(guard2.get(), &value);

    // Move assign
    safe_hazard_guard guard3;
    guard3 = std::move(guard2);
    EXPECT_EQ(guard2.get(), nullptr);
    EXPECT_EQ(guard3.get(), &value);
}

// TC-005: Retire without protection
TEST_F(SafeHazardPointerTest, RetireWithoutProtection) {
    std::atomic<bool> deleted{false};
    int* ptr = new int(42);

    safe_hazard_pointer_domain::instance().retire(ptr, [&deleted](void* p) {
        deleted = true;
        delete static_cast<int*>(p);
    });

    safe_hazard_pointer_domain::instance().collect();
    EXPECT_TRUE(deleted.load());
}

// TC-006: safe_retire_hazard helper
TEST_F(SafeHazardPointerTest, SafeRetireHazardHelper) {
    struct TestObj {
        static std::atomic<int>& destructor_count() {
            static std::atomic<int> count{0};
            return count;
        }

        ~TestObj() {
            destructor_count()++;
        }
    };

    TestObj::destructor_count() = 0;

    TestObj* obj = new TestObj();
    safe_retire_hazard(obj);

    safe_hazard_pointer_domain::instance().collect();
    EXPECT_EQ(TestObj::destructor_count().load(), 1);
}

// TC-007: Concurrent protection and retirement
TEST_F(SafeHazardPointerTest, ConcurrentProtectionAndRetirement) {
    constexpr int NUM_ITERATIONS = 100;
    std::atomic<bool> stop{false};
    std::atomic<int> protected_accesses{0};

    // Shared data
    std::atomic<int*> shared_ptr{new int(0)};

    // Reader thread - protects and reads
    std::thread reader([&]() {
        while (!stop.load(std::memory_order_acquire)) {
            safe_hazard_guard guard;
            int* p = shared_ptr.load(std::memory_order_acquire);
            guard.protect(p);

            // Double-check pattern
            if (shared_ptr.load(std::memory_order_acquire) == p && p) {
                [[maybe_unused]] int val = *p;  // Safe access
                protected_accesses++;
            }
        }
    });

    // Writer thread - replaces and retires
    std::thread writer([&]() {
        // Start once the reader is running; otherwise the writer can finish
        // before the reader's first access and nothing runs concurrently.
        while (protected_accesses.load(std::memory_order_acquire) == 0) {
            std::this_thread::yield();
        }
        for (int i = 0; i < NUM_ITERATIONS; ++i) {
            int* new_ptr = new int(i);
            int* old_ptr = shared_ptr.exchange(new_ptr, std::memory_order_acq_rel);
            if (old_ptr) {
                safe_retire_hazard(old_ptr);
            }
            std::this_thread::yield();
        }
    });

    writer.join();
    stop = true;
    reader.join();

    // Cleanup
    int* final_ptr = shared_ptr.load();
    if (final_ptr) {
        delete final_ptr;
    }
    safe_hazard_pointer_domain::instance().collect();

    EXPECT_GT(protected_accesses.load(), 0);
}

// TC-008: Multi-threaded stress test
TEST_F(SafeHazardPointerTest, MultiThreadedStress) {
    constexpr int NUM_THREADS = 4;
    constexpr int ITERATIONS = 500;

    std::atomic<int> retire_count{0};
    std::atomic<int> delete_count{0};

    std::vector<std::thread> threads;
    for (int i = 0; i < NUM_THREADS; ++i) {
        threads.emplace_back([&, i]() {
            for (int j = 0; j < ITERATIONS; ++j) {
                int* ptr = new int(i * ITERATIONS + j);

                {
                    safe_hazard_guard guard(ptr);
                    std::this_thread::yield();
                }

                safe_hazard_pointer_domain::instance().retire(ptr, [&delete_count](void* p) {
                    delete_count++;
                    delete static_cast<int*>(p);
                });
                retire_count++;

                if (j % 50 == 0) {
                    safe_hazard_pointer_domain::instance().collect();
                }
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // Final collection
    for (int i = 0; i < 10; ++i) {
        safe_hazard_pointer_domain::instance().collect();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    EXPECT_EQ(retire_count.load(), NUM_THREADS * ITERATIONS);
    // All retired objects should eventually be deleted
    EXPECT_EQ(delete_count.load(), NUM_THREADS * ITERATIONS);
}

// TC-009: Statistics tracking
TEST_F(SafeHazardPointerTest, StatisticsTracking) {
    auto& domain = safe_hazard_pointer_domain::instance();

    size_t initial_retired = domain.retired_count();

    // Retire some objects
    for (int i = 0; i < 10; ++i) {
        int* ptr = new int(i);
        domain.retire(ptr, [](void* p) { delete static_cast<int*>(p); });
    }

    EXPECT_GE(domain.retired_count(), initial_retired + 10);

    // Collect
    domain.collect();

    // Retired count should decrease (objects deleted)
    EXPECT_LT(domain.retired_count(), initial_retired + 10);
}

// TC-010: Guard re-protect
TEST_F(SafeHazardPointerTest, GuardReprotect) {
    int val1 = 1;
    int val2 = 2;

    safe_hazard_guard guard(&val1);
    EXPECT_EQ(guard.get(), &val1);

    guard.protect(&val2);
    EXPECT_EQ(guard.get(), &val2);

    guard.clear();
    EXPECT_EQ(guard.get(), nullptr);
}

// TC-011: Typed domain
TEST_F(SafeHazardPointerTest, TypedDomain) {
    struct Node {
        int value;
        explicit Node(int v) : value(v) {}
    };

    auto& domain = typed_safe_hazard_domain<Node>::instance();

    Node* node = new Node(42);
    domain.retire(node);
    domain.collect();
    // Node should be deleted
}

// ============================================
// Per-thread retired lists and reserved records (Issue #776)
// ============================================

// A thread keeps what it retires in its own list. When it exits, the list
// must reach the domain, or the objects are never reclaimed.
TEST_F(SafeHazardPointerTest, RetiredObjectsOfExitedThreadAreCollectedByAnotherThread) {
    auto& domain = safe_hazard_pointer_domain::instance();
    std::atomic<bool> deleted{false};

    std::thread retiring_thread([&]() {
        int* object = new int(1);
        domain.retire(object, [&deleted](void* p) {
            deleted = true;
            delete static_cast<int*>(p);
        });
    });
    retiring_thread.join();

    // Reclaim functions do not run while a thread exits.
    EXPECT_FALSE(deleted.load());

    domain.collect();
    EXPECT_TRUE(deleted.load());
}

// A reclaim function may retire another object. With the retired list behind
// one mutex this deadlocked.
TEST_F(SafeHazardPointerTest, ReclaimFunctionMayRetire) {
    auto& domain = safe_hazard_pointer_domain::instance();
    std::atomic<int> reclaimed{0};

    int* first = new int(1);
    int* second = new int(2);

    domain.retire(first, [&reclaimed, second](void* p) {
        delete static_cast<int*>(p);
        reclaimed++;
        safe_hazard_pointer_domain::instance().retire(second, [&reclaimed](void* q) {
            delete static_cast<int*>(q);
            reclaimed++;
        });
    });

    domain.collect();
    EXPECT_EQ(reclaimed.load(), 1);  // the second object is left for a later collection

    domain.collect();
    EXPECT_EQ(reclaimed.load(), 2);
}

// The overload without std::function keeps its context alive until the
// object is reclaimed and passes the context pointer to the function.
TEST_F(SafeHazardPointerTest, ContextIsKeptAliveUntilReclaim) {
    auto& domain = safe_hazard_pointer_domain::instance();

    struct tracker {
        std::atomic<int>* calls;
    };

    std::atomic<int> calls{0};
    auto context = std::make_shared<tracker>(tracker{&calls});
    std::weak_ptr<tracker> observer = context;

    int* object = new int(7);
    domain.retire(
        object,
        [](void* p, void* ctx) {
            static_cast<tracker*>(ctx)->calls->fetch_add(1);
            delete static_cast<int*>(p);
        },
        context);
    context.reset();

    {
        safe_hazard_guard guard(object);
        domain.collect();
        EXPECT_FALSE(observer.expired()) << "context released before the object was reclaimed";
        EXPECT_EQ(calls.load(), 0);
    }

    domain.collect();
    EXPECT_EQ(calls.load(), 1);
    EXPECT_TRUE(observer.expired());
}

// A thread reserves two records. More guards than that must still get a
// record each, and none may be handed out twice.
TEST_F(SafeHazardPointerTest, MoreGuardsThanReservedRecordsAllProtect) {
    auto& domain = safe_hazard_pointer_domain::instance();
    constexpr int OBJECTS = 5;

    std::atomic<int> deleted{0};
    std::vector<int*> objects;
    for (int i = 0; i < OBJECTS; ++i) {
        objects.push_back(new int(i));
    }

    {
        std::vector<safe_hazard_guard> guards;
        for (int* object : objects) {
            guards.emplace_back(object);
        }
        EXPECT_EQ(domain.active_count(), static_cast<size_t>(OBJECTS));

        for (int* object : objects) {
            domain.retire(object, [&deleted](void* p) {
                deleted++;
                delete static_cast<int*>(p);
            });
        }

        domain.collect();
        EXPECT_EQ(deleted.load(), 0);
    }

    EXPECT_EQ(domain.active_count(), 0u);
    domain.collect();
    EXPECT_EQ(deleted.load(), OBJECTS);
}

// A guard can be moved to another thread. While that thread holds it, the
// thread that created it must not reuse the record for its next guards.
TEST_F(SafeHazardPointerTest, GuardMovedToAnotherThreadKeepsProtecting) {
    auto& domain = safe_hazard_pointer_domain::instance();

    int* object = new int(1);
    std::atomic<bool> deleted{false};
    std::atomic<bool> release{false};

    safe_hazard_guard guard(object);
    std::thread holder([moved = std::move(guard), &release]() mutable {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        // moved is destroyed here, on this thread
    });

    // New guards on the creating thread, while the moved one is alive.
    {
        int other = 0;
        safe_hazard_guard first(&other);
        safe_hazard_guard second(&other);
        safe_hazard_guard third(&other);
    }

    domain.retire(object, [&deleted](void* p) {
        deleted = true;
        delete static_cast<int*>(p);
    });
    domain.collect();
    EXPECT_FALSE(deleted.load()) << "the moved guard no longer protects the object";

    release.store(true, std::memory_order_release);
    holder.join();

    domain.collect();
    EXPECT_TRUE(deleted.load());
}

// Records reserved by a thread go back to the domain when the thread exits.
// Otherwise every new thread adds records and every scan gets longer.
TEST_F(SafeHazardPointerTest, ThreadsReuseRecordsOfExitedThreads) {
    auto& domain = safe_hazard_pointer_domain::instance();

    auto run_thread_with_guards = []() {
        std::thread worker([]() {
            int value = 0;
            safe_hazard_guard first(&value);
            safe_hazard_guard second(&value, 1);
        });
        worker.join();
    };

    run_thread_with_guards();
    const size_t records_before = domain.record_count();

    for (int i = 0; i < 50; ++i) {
        run_thread_with_guards();
    }

    EXPECT_EQ(domain.record_count(), records_before);
}
