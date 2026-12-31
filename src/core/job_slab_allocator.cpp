// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/core/job_slab_allocator.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <new>

#if defined(_WIN32)
#include <malloc.h>
#endif

#if defined(__has_feature)
#define THREAD_HAS_ASAN __has_feature(address_sanitizer)
#define THREAD_HAS_MSAN __has_feature(memory_sanitizer)
#else
#define THREAD_HAS_ASAN 0
#define THREAD_HAS_MSAN 0
#endif

#if !THREAD_ENABLE_JOB_SLAB_ALLOCATOR || defined(__SANITIZE_ADDRESS__) || THREAD_HAS_ASAN || THREAD_HAS_MSAN
#define THREAD_SLAB_BYPASS 1
#else
#define THREAD_SLAB_BYPASS 0
#endif

#if defined(_MSC_VER)
#define THREAD_SLAB_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define THREAD_SLAB_NOINLINE __attribute__((noinline))
#else
#define THREAD_SLAB_NOINLINE
#endif

namespace kcenon::thread
{
	namespace
	{
		[[nodiscard]] auto global_new_aligned(std::size_t size, std::size_t alignment) -> void*
		{
#if defined(__cpp_aligned_new)
			if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
			{
				return ::operator new(size, std::align_val_t{alignment});
			}
#endif
			return ::operator new(size);
		}

		[[nodiscard]] auto global_new_aligned_nothrow(std::size_t size, std::size_t alignment) noexcept
			-> void*
		{
#if defined(__cpp_aligned_new)
			if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
			{
				return ::operator new(size, std::align_val_t{alignment}, std::nothrow);
			}
#endif
			return ::operator new(size, std::nothrow);
		}

		void global_delete_ptr(void* ptr) noexcept
		{
			::operator delete(ptr);
		}

		void global_delete_sized(void* ptr, std::size_t size) noexcept
		{
#if defined(__cpp_sized_deallocation)
			::operator delete(ptr, size);
#else
			(void)size;
			::operator delete(ptr);
#endif
		}

		void global_delete_aligned(void* ptr, std::size_t alignment) noexcept
		{
#if defined(__cpp_aligned_new)
			if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
			{
				::operator delete(ptr, std::align_val_t{alignment});
				return;
			}
#endif
			::operator delete(ptr);
		}

		void global_delete_sized_aligned(void* ptr, std::size_t size, std::size_t alignment) noexcept
		{
#if defined(__cpp_aligned_new)
			if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
			{
#if defined(__cpp_sized_deallocation)
				::operator delete(ptr, size, std::align_val_t{alignment});
#else
				(void)size;
				::operator delete(ptr, std::align_val_t{alignment});
#endif
				return;
			}
#endif
			global_delete_sized(ptr, size);
		}

#if !THREAD_SLAB_BYPASS
		// Use 128-byte isolation to eliminate false sharing on both 64B (x86_64)
		// and 128B (Apple Silicon) hardware cache lines.
		inline constexpr std::size_t kSlabCacheLine = 128;
		inline constexpr std::size_t kNumSizeClasses = 4;
		inline constexpr std::size_t kClassSizes[kNumSizeClasses] = {64, 128, 192, 256};
		inline constexpr std::size_t kHeaderReserve = 512;
		inline constexpr std::size_t kPageMask = ~(kJobSlabPageSize - 1);
		inline constexpr std::uint64_t kSlabMagic = 0x4B434E5F534C4142ULL; // "KCN_SLAB"

		// Bit layout of SlabHeader::remote_state:
		// - bits  0..31: remote deallocation count (incremented wait-free by workers)
		// - bits 32..62: expected remote frees recorded when owner thread exits
		// - bit      63: orphaned flag set via fetch_or when owner thread exits
		inline constexpr std::uint64_t kOrphanedBit = std::uint64_t{1} << 63;
		inline constexpr std::uint64_t kRemoteCountMask = 0xFFFFFFFFULL;
		inline constexpr std::size_t kExpectedShift = 32;
		inline constexpr std::uint64_t kExpectedMask = 0x7FFFFFFFULL;

		inline constexpr std::size_t kMaxRetainedEmptySlabs = 8;
		inline constexpr std::size_t kMaxProbeSlabs = 2;
		inline constexpr std::size_t kReclaimBudget = 2;

		static_assert((kJobSlabPageSize & (kJobSlabPageSize - 1)) == 0,
					  "kJobSlabPageSize must be a power of two");
		static_assert(kHeaderReserve % kJobSlabMaxAlignment == 0,
					  "kHeaderReserve must preserve maximum slab alignment");

		struct alignas(kSlabCacheLine) SlabHeader
		{
			// Line 0: Immutable metadata initialized before publication (read-shared).
			std::uint64_t magic;
			std::uint64_t owner_id;
			std::uint16_t class_index;
			std::uint16_t slot_size;
			std::uint32_t capacity;

			// Line 1: Owner-thread exclusive state (zero atomics, never touched by workers).
			alignas(kSlabCacheLine) std::uint32_t bump_index;
			std::uint32_t local_freed;
			std::uint8_t probe_misses;
			SlabHeader* prev;
			SlabHeader* next;

			// Line 2: Wait-free remote free counter + orphan teardown state.
			alignas(kSlabCacheLine) std::atomic<std::uint64_t> remote_state;
		};

		static_assert(sizeof(SlabHeader) <= kHeaderReserve,
					  "SlabHeader must fit inside kHeaderReserve bytes");

		struct GlobalStats
		{
			std::atomic<std::uint64_t> slabs_created{0};
			std::atomic<std::uint64_t> slabs_destroyed{0};
			std::atomic<std::uint64_t> active_slabs{0};
			std::atomic<std::uint64_t> fallback_allocations{0};
		};

		GlobalStats g_stats;
		std::atomic<std::uint64_t> g_next_owner_id{1};

		/**
		 * @brief Trivially-destructible slab-page hash set guarded by atomic_flag.
		 *
		 * Frees its backing array immediately when active page count reaches zero so
		 * static destruction order never fails and Valgrind reports 0 reachable bytes.
		 */
		struct SlabRegistry
		{
			std::atomic_flag lock = ATOMIC_FLAG_INIT;
			std::uintptr_t* buckets{nullptr};
			std::size_t capacity{0};
			std::size_t count{0};

			void acquire() noexcept
			{
				while (lock.test_and_set(std::memory_order_acquire))
				{
				}
			}

			void release() noexcept
			{
				lock.clear(std::memory_order_release);
			}

			static auto hash_page(std::uintptr_t page) noexcept -> std::size_t
			{
				std::size_t h = static_cast<std::size_t>(page >> 16);
				h ^= h >> 17;
				h *= 0xED5AD4BBULL;
				h ^= h >> 11;
				return h;
			}

			auto rehash(std::size_t new_capacity) noexcept -> bool
			{
				auto* next_buckets = static_cast<std::uintptr_t*>(
					std::calloc(new_capacity, sizeof(std::uintptr_t)));
				if (next_buckets == nullptr)
				{
					return false;
				}
				const std::size_t mask = new_capacity - 1;
				for (std::size_t i = 0; i < capacity; ++i)
				{
					const std::uintptr_t key = buckets[i];
					if (key != 0)
					{
						std::size_t idx = hash_page(key) & mask;
						while (next_buckets[idx] != 0)
						{
							idx = (idx + 1) & mask;
						}
						next_buckets[idx] = key;
					}
				}
				std::free(buckets);
				buckets = next_buckets;
				capacity = new_capacity;
				return true;
			}

			void insert(std::uintptr_t page) noexcept
			{
				acquire();
				if (capacity == 0)
				{
					(void)rehash(256);
				}
				else if ((count + 1) * 2 >= capacity)
				{
					(void)rehash(capacity * 2);
				}
				if (buckets != nullptr)
				{
					const std::size_t mask = capacity - 1;
					std::size_t idx = hash_page(page) & mask;
					while (buckets[idx] != 0)
					{
						if (buckets[idx] == page)
						{
							release();
							return;
						}
						idx = (idx + 1) & mask;
					}
					buckets[idx] = page;
					++count;
				}
				release();
			}

			void erase(std::uintptr_t page) noexcept
			{
				acquire();
				if (buckets != nullptr && capacity > 0)
				{
					const std::size_t mask = capacity - 1;
					std::size_t idx = hash_page(page) & mask;
					while (buckets[idx] != 0)
					{
						if (buckets[idx] == page)
						{
							buckets[idx] = 0;
							--count;
							// Backward-shift deletion preserves open-addressing probe chains.
							std::size_t next_idx = (idx + 1) & mask;
							while (buckets[next_idx] != 0)
							{
								const std::uintptr_t moved = buckets[next_idx];
								const std::size_t ideal = hash_page(moved) & mask;
								const bool wrapped =
									(next_idx >= idx)
										? (ideal <= idx || ideal > next_idx)
										: (ideal <= idx && ideal > next_idx);
								if (wrapped)
								{
									buckets[idx] = moved;
									buckets[next_idx] = 0;
									idx = next_idx;
								}
								next_idx = (next_idx + 1) & mask;
							}
							break;
						}
						idx = (idx + 1) & mask;
					}
					if (count == 0)
					{
						std::free(buckets);
						buckets = nullptr;
						capacity = 0;
					}
				}
				release();
			}

			[[nodiscard]] auto contains(std::uintptr_t page) noexcept -> bool
			{
				acquire();
				bool found = false;
				if (buckets != nullptr && capacity > 0)
				{
					const std::size_t mask = capacity - 1;
					std::size_t idx = hash_page(page) & mask;
					while (buckets[idx] != 0)
					{
						if (buckets[idx] == page)
						{
							found = true;
							break;
						}
						idx = (idx + 1) & mask;
					}
				}
				release();
				return found;
			}
		};

		SlabRegistry g_slab_registry;

		[[nodiscard]] auto allocate_aligned_page() noexcept -> void*
		{
#if defined(_WIN32)
			return _aligned_malloc(kJobSlabPageSize, kJobSlabPageSize);
#else
			void* ptr = nullptr;
			if (posix_memalign(&ptr, kJobSlabPageSize, kJobSlabPageSize) != 0)
			{
				return nullptr;
			}
			return ptr;
#endif
		}

		void free_aligned_page(void* ptr) noexcept
		{
#if defined(_WIN32)
			_aligned_free(ptr);
#else
			std::free(ptr);
#endif
		}

		[[nodiscard]] constexpr auto size_class_for(std::size_t size, std::size_t alignment) noexcept
			-> std::size_t
		{
			if (alignment <= 64)
			{
				if (size <= 64)
				{
					return 0; // 64 B, 64B aligned
				}
				if (size <= 128)
				{
					return 1; // 128 B, 128B aligned
				}
				if (size <= 192)
				{
					return 2; // 192 B, 64B aligned
				}
				return 3; // 256 B, 256B aligned
			}
			if (alignment <= 128 && size <= 128)
			{
				return 1; // 128 B, 128B aligned
			}
			return 3; // 256 B, 256B aligned
		}

		[[nodiscard]] auto create_slab(std::size_t class_index,
									   std::uint64_t owner_id,
									   bool start_orphaned) noexcept -> SlabHeader*
		{
			void* page = allocate_aligned_page();
			if (page == nullptr)
			{
				return nullptr;
			}

			const std::size_t slot_size = kClassSizes[class_index];
			const std::uint32_t capacity =
				static_cast<std::uint32_t>((kJobSlabPageSize - kHeaderReserve) / slot_size);

			auto* slab = new (page) SlabHeader;
			slab->magic = kSlabMagic;
			slab->owner_id = owner_id;
			slab->class_index = static_cast<std::uint16_t>(class_index);
			slab->slot_size = static_cast<std::uint16_t>(slot_size);
			slab->capacity = capacity;
			slab->bump_index = start_orphaned ? 1 : 0;
			slab->local_freed = 0;
			slab->probe_misses = 0;
			slab->prev = nullptr;
			slab->next = nullptr;
			slab->remote_state.store(
				start_orphaned ? (kOrphanedBit | (std::uint64_t{1} << kExpectedShift)) : 0,
				std::memory_order_relaxed);

			g_slab_registry.insert(reinterpret_cast<std::uintptr_t>(slab));
			g_stats.slabs_created.fetch_add(1, std::memory_order_relaxed);
			g_stats.active_slabs.fetch_add(1, std::memory_order_relaxed);
			return slab;
		}

		void destroy_slab(SlabHeader* slab) noexcept
		{
			g_slab_registry.erase(reinterpret_cast<std::uintptr_t>(slab));
			slab->magic = 0;
			slab->~SlabHeader();
			free_aligned_page(slab);
			g_stats.slabs_destroyed.fetch_add(1, std::memory_order_relaxed);
			g_stats.active_slabs.fetch_sub(1, std::memory_order_relaxed);
		}

		[[nodiscard]] inline auto bump_slot(SlabHeader* slab) noexcept -> void*
		{
			auto* base = reinterpret_cast<std::uint8_t*>(slab) + kHeaderReserve;
			void* ptr = base + static_cast<std::size_t>(slab->bump_index) * slab->slot_size;
			++slab->bump_index;
			return ptr;
		}

		[[nodiscard]] auto try_reset_slab(SlabHeader* slab) noexcept -> bool
		{
			if (slab->bump_index == 0)
			{
				slab->probe_misses = 0;
				return true;
			}
			if (slab->local_freed == slab->bump_index)
			{
				slab->bump_index = 0;
				slab->local_freed = 0;
				slab->probe_misses = 0;
				return true;
			}
			const std::uint32_t remote = static_cast<std::uint32_t>(
				slab->remote_state.load(std::memory_order_acquire) & kRemoteCountMask);
			if (slab->local_freed + remote == slab->bump_index)
			{
				// Acquire above establishes happens-before with all worker destructors
				// on every previously allocated slot in this slab before resetting.
				slab->bump_index = 0;
				slab->local_freed = 0;
				slab->probe_misses = 0;
				slab->remote_state.store(0, std::memory_order_relaxed);
				return true;
			}
			return false;
		}

		// Each owned slab lives in exactly one disjoint state:
		// 1. active (tl_anchor.active[cls], detached: prev == next == nullptr)
		// 2. busy   (in busy_head..busy_tail FIFO list, waiting for in-flight completions)
		// 3. empty  (in empty_head LIFO list, reset and ready for O(1) reuse)
		struct SlabBin
		{
			SlabHeader* busy_head{nullptr};
			SlabHeader* busy_tail{nullptr};
			std::size_t busy_count{0};

			SlabHeader* empty_head{nullptr};
			std::size_t empty_count{0};

			void push_busy_back(SlabHeader* slab) noexcept
			{
				slab->prev = busy_tail;
				slab->next = nullptr;
				if (busy_tail != nullptr)
				{
					busy_tail->next = slab;
				}
				else
				{
					busy_head = slab;
				}
				busy_tail = slab;
				++busy_count;
			}

			void unlink_busy(SlabHeader* slab) noexcept
			{
				if (slab->prev != nullptr)
				{
					slab->prev->next = slab->next;
				}
				else
				{
					busy_head = slab->next;
				}
				if (slab->next != nullptr)
				{
					slab->next->prev = slab->prev;
				}
				else
				{
					busy_tail = slab->prev;
				}
				slab->prev = nullptr;
				slab->next = nullptr;
				--busy_count;
			}

			void move_busy_to_back(SlabHeader* slab) noexcept
			{
				if (slab == busy_tail || busy_count <= 1)
				{
					return;
				}
				if (slab->prev != nullptr)
				{
					slab->prev->next = slab->next;
				}
				else
				{
					busy_head = slab->next;
				}
				if (slab->next != nullptr)
				{
					slab->next->prev = slab->prev;
				}
				slab->prev = busy_tail;
				slab->next = nullptr;
				busy_tail->next = slab;
				busy_tail = slab;
			}

			void push_empty(SlabHeader* slab) noexcept
			{
				slab->prev = nullptr;
				slab->next = empty_head;
				empty_head = slab;
				++empty_count;
			}

			[[nodiscard]] auto pop_empty() noexcept -> SlabHeader*
			{
				if (empty_head == nullptr)
				{
					return nullptr;
				}
				SlabHeader* slab = empty_head;
				empty_head = slab->next;
				slab->prev = nullptr;
				slab->next = nullptr;
				--empty_count;
				return slab;
			}
		};

		class ThreadSlabCache;

		// Single trivial TLS anchor avoids multiple TLS lookups and skips registering
		// a TLS destructor on pure worker threads that only free remote jobs.
		struct ThreadLocalAnchor
		{
			SlabHeader* active[kNumSizeClasses]{nullptr, nullptr, nullptr, nullptr};
			ThreadSlabCache* cache{nullptr};
			std::uint64_t owner_id{0};
			bool destroyed{false};
		};

		thread_local ThreadLocalAnchor tl_anchor;

		class ThreadSlabCache
		{
		public:
			ThreadSlabCache() noexcept
				: owner_id_(g_next_owner_id.fetch_add(1, std::memory_order_relaxed))
			{
				tl_anchor.owner_id = owner_id_;
				tl_anchor.cache = this;
			}

			~ThreadSlabCache()
			{
				SlabHeader* active_copy[kNumSizeClasses];
				for (std::size_t c = 0; c < kNumSizeClasses; ++c)
				{
					active_copy[c] = tl_anchor.active[c];
					tl_anchor.active[c] = nullptr;
				}
				tl_anchor.owner_id = 0;
				tl_anchor.cache = nullptr;
				tl_anchor.destroyed = true;

				for (std::size_t c = 0; c < kNumSizeClasses; ++c)
				{
					if (active_copy[c] != nullptr)
					{
						orphan_or_destroy(active_copy[c]);
					}
					while (SlabHeader* empty = bins_[c].pop_empty())
					{
						destroy_slab(empty);
					}
					SlabHeader* cur = bins_[c].busy_head;
					while (cur != nullptr)
					{
						SlabHeader* next = cur->next;
						orphan_or_destroy(cur);
						cur = next;
					}
					bins_[c] = SlabBin{};
				}
			}

			ThreadSlabCache(const ThreadSlabCache&) = delete;
			auto operator=(const ThreadSlabCache&) -> ThreadSlabCache& = delete;

			void deallocate_local(SlabHeader* slab) noexcept
			{
				++slab->local_freed;

				const std::size_t cls = slab->class_index;
				SlabHeader*& active = tl_anchor.active[cls];
				if (slab == active)
				{
					if (slab->local_freed == slab->bump_index)
					{
						slab->bump_index = 0;
						slab->local_freed = 0;
						slab->probe_misses = 0;
					}
					return;
				}

				// Non-active owned slabs reside in bins_[cls].busy.
				if (slab->local_freed == slab->bump_index)
				{
					slab->bump_index = 0;
					slab->local_freed = 0;
					slab->probe_misses = 0;
				}
				else if (!(slab->bump_index == slab->capacity && try_reset_slab(slab)))
				{
					return;
				}

				SlabBin& bin = bins_[cls];
				bin.unlink_busy(slab);
				if (active == nullptr)
				{
					active = slab;
				}
				else if (bin.empty_count < kMaxRetainedEmptySlabs)
				{
					bin.push_empty(slab);
				}
				else
				{
					destroy_slab(slab);
				}
			}

			void trim() noexcept
			{
				for (std::size_t c = 0; c < kNumSizeClasses; ++c)
				{
					SlabBin& bin = bins_[c];
					while (SlabHeader* empty = bin.pop_empty())
					{
						destroy_slab(empty);
					}

					SlabHeader*& active = tl_anchor.active[c];
					if (active != nullptr && try_reset_slab(active))
					{
						destroy_slab(active);
						active = nullptr;
					}

					SlabHeader* cur = bin.busy_head;
					while (cur != nullptr)
					{
						SlabHeader* next = cur->next;
						if (try_reset_slab(cur))
						{
							bin.unlink_busy(cur);
							destroy_slab(cur);
						}
						cur = next;
					}

					if (active == nullptr && bin.busy_head != nullptr)
					{
						// Leave busy slabs in busy list; next refill or alloc promotes reset slabs.
					}
				}
			}

			[[nodiscard]] THREAD_SLAB_NOINLINE auto refill_and_allocate(std::size_t class_index) noexcept
				-> void*
			{
				SlabBin& bin = bins_[class_index];
				SlabHeader*& active = tl_anchor.active[class_index];

				if (active != nullptr)
				{
					if (try_reset_slab(active))
					{
						return bump_slot(active);
					}
					bin.push_busy_back(active);
					active = nullptr;
				}

				if (SlabHeader* recycled = bin.pop_empty(); recycled != nullptr)
				{
					active = recycled;
					return bump_slot(recycled);
				}

				SlabHeader* chosen = nullptr;
				const std::size_t max_probes = (std::min)(kMaxProbeSlabs, bin.busy_count);
				SlabHeader* cur = bin.busy_head;
				std::size_t reclaimed = 0;

				for (std::size_t probed = 0; cur != nullptr && probed < max_probes; ++probed)
				{
					SlabHeader* next = cur->next;
					if (try_reset_slab(cur))
					{
						bin.unlink_busy(cur);
						if (chosen == nullptr)
						{
							chosen = cur;
						}
						else if (bin.empty_count < kMaxRetainedEmptySlabs)
						{
							bin.push_empty(cur);
						}
						else if (reclaimed < kReclaimBudget)
						{
							destroy_slab(cur);
							++reclaimed;
						}
						else
						{
							bin.push_empty(cur);
						}
					}
					else
					{
						const bool zero_completions =
							(cur->local_freed == 0 &&
							 (cur->remote_state.load(std::memory_order_relaxed) &
							  kRemoteCountMask) == 0);
						if (++cur->probe_misses >= 4)
						{
							cur->probe_misses = 0;
							bin.move_busy_to_back(cur);
						}
						if (zero_completions)
						{
							break;
						}
					}
					cur = next;
				}

				if (chosen != nullptr)
				{
					active = chosen;
					return bump_slot(chosen);
				}

				SlabHeader* fresh = create_slab(class_index, owner_id_, false);
				if (fresh == nullptr)
				{
					return nullptr;
				}
				active = fresh;
				return bump_slot(fresh);
			}

		private:
			static void orphan_or_destroy(SlabHeader* slab) noexcept
			{
				const std::uint32_t expected = slab->bump_index - slab->local_freed;
				if (expected == 0)
				{
					destroy_slab(slab);
					return;
				}

				const std::uint64_t mask =
					kOrphanedBit | (static_cast<std::uint64_t>(expected) << kExpectedShift);
				const std::uint64_t next =
					slab->remote_state.fetch_or(mask, std::memory_order_acq_rel) | mask;
				const std::uint32_t freed = static_cast<std::uint32_t>(next & kRemoteCountMask);
				if (freed == expected)
				{
					destroy_slab(slab);
				}
			}

			std::uint64_t owner_id_{0};
			SlabBin bins_[kNumSizeClasses];
		};

		[[nodiscard]] auto allocate_late_orphan(std::size_t class_index) noexcept -> void*
		{
			const std::uint64_t orphan_id = g_next_owner_id.fetch_add(1, std::memory_order_relaxed);
			SlabHeader* slab = create_slab(class_index, orphan_id, true);
			if (slab == nullptr)
			{
				return nullptr;
			}
			return reinterpret_cast<std::uint8_t*>(slab) + kHeaderReserve;
		}

		[[nodiscard]] THREAD_SLAB_NOINLINE auto allocate_slab_slow(std::size_t class_index) noexcept
			-> void*
		{
			if (tl_anchor.cache != nullptr)
			{
				return tl_anchor.cache->refill_and_allocate(class_index);
			}
			if (tl_anchor.destroyed)
			{
				return allocate_late_orphan(class_index);
			}
			thread_local ThreadSlabCache instance;
			return instance.refill_and_allocate(class_index);
		}

		[[nodiscard]] inline auto allocate_slab_slot(std::size_t size,
													 std::size_t alignment) noexcept -> void*
		{
			const std::size_t class_index = size_class_for(size, alignment);
			if (SlabHeader* active = tl_anchor.active[class_index];
				active != nullptr && active->bump_index < active->capacity) [[likely]]
			{
				return bump_slot(active);
			}
			return allocate_slab_slow(class_index);
		}

		void free_slab_slot(void* ptr) noexcept
		{
			auto* slab =
				reinterpret_cast<SlabHeader*>(reinterpret_cast<std::uintptr_t>(ptr) & kPageMask);
			const ThreadLocalAnchor& anchor = tl_anchor;
			if (anchor.owner_id != 0 && slab->owner_id == anchor.owner_id &&
				anchor.cache != nullptr)
			{
				anchor.cache->deallocate_local(slab);
				return;
			}

			const std::uint64_t next =
				slab->remote_state.fetch_add(1, std::memory_order_acq_rel) + 1;
			if ((next & kOrphanedBit) != 0) [[unlikely]]
			{
				const std::uint32_t freed = static_cast<std::uint32_t>(next & kRemoteCountMask);
				const std::uint32_t expected =
					static_cast<std::uint32_t>((next >> kExpectedShift) & kExpectedMask);
				if (freed == expected)
				{
					destroy_slab(slab);
				}
			}
		}

		[[nodiscard]] auto is_slab_pointer(void* ptr) noexcept -> bool
		{
			const std::uintptr_t page = reinterpret_cast<std::uintptr_t>(ptr) & kPageMask;
			return g_slab_registry.contains(page);
		}
#endif // !THREAD_SLAB_BYPASS
	} // namespace

	auto job_slab_allocator::allocate(std::size_t size) -> void*
	{
#if THREAD_SLAB_BYPASS
		return ::operator new(size);
#else
		if (size <= kJobSlabMaxObjectSize)
		{
			if (void* ptr = allocate_slab_slot(size, sizeof(void*)); ptr != nullptr)
			{
				return ptr;
			}
		}
		g_stats.fallback_allocations.fetch_add(1, std::memory_order_relaxed);
		return ::operator new(size);
#endif
	}

	auto job_slab_allocator::allocate(std::size_t size, std::align_val_t align) -> void*
	{
		const auto alignment = static_cast<std::size_t>(align);
#if THREAD_SLAB_BYPASS
		return global_new_aligned(size, alignment);
#else
		if (size <= kJobSlabMaxObjectSize && alignment <= kJobSlabMaxAlignment)
		{
			if (void* ptr = allocate_slab_slot(size, alignment); ptr != nullptr)
			{
				return ptr;
			}
		}
		g_stats.fallback_allocations.fetch_add(1, std::memory_order_relaxed);
		return global_new_aligned(size, alignment);
#endif
	}

	auto job_slab_allocator::allocate_nothrow(std::size_t size) noexcept -> void*
	{
#if THREAD_SLAB_BYPASS
		return ::operator new(size, std::nothrow);
#else
		if (size <= kJobSlabMaxObjectSize)
		{
			if (void* ptr = allocate_slab_slot(size, sizeof(void*)); ptr != nullptr)
			{
				return ptr;
			}
		}
		g_stats.fallback_allocations.fetch_add(1, std::memory_order_relaxed);
		return ::operator new(size, std::nothrow);
#endif
	}

	auto job_slab_allocator::allocate_nothrow(std::size_t size, std::align_val_t align) noexcept
		-> void*
	{
		const auto alignment = static_cast<std::size_t>(align);
#if THREAD_SLAB_BYPASS
		return global_new_aligned_nothrow(size, alignment);
#else
		if (size <= kJobSlabMaxObjectSize && alignment <= kJobSlabMaxAlignment)
		{
			if (void* ptr = allocate_slab_slot(size, alignment); ptr != nullptr)
			{
				return ptr;
			}
		}
		g_stats.fallback_allocations.fetch_add(1, std::memory_order_relaxed);
		return global_new_aligned_nothrow(size, alignment);
#endif
	}

	void job_slab_allocator::deallocate(void* ptr) noexcept
	{
		if (ptr == nullptr)
		{
			return;
		}
#if THREAD_SLAB_BYPASS
		global_delete_ptr(ptr);
#else
		if (is_slab_pointer(ptr))
		{
			free_slab_slot(ptr);
			return;
		}
		global_delete_ptr(ptr);
#endif
	}

	void job_slab_allocator::deallocate(void* ptr, std::size_t size) noexcept
	{
		if (ptr == nullptr)
		{
			return;
		}
#if THREAD_SLAB_BYPASS
		global_delete_sized(ptr, size);
#else
		if (size <= kJobSlabMaxObjectSize)
		{
			free_slab_slot(ptr);
			return;
		}
		global_delete_sized(ptr, size);
#endif
	}

	void job_slab_allocator::deallocate(void* ptr, std::align_val_t align) noexcept
	{
		if (ptr == nullptr)
		{
			return;
		}
		const auto alignment = static_cast<std::size_t>(align);
#if THREAD_SLAB_BYPASS
		global_delete_aligned(ptr, alignment);
#else
		if (alignment <= kJobSlabMaxAlignment && is_slab_pointer(ptr))
		{
			free_slab_slot(ptr);
			return;
		}
		global_delete_aligned(ptr, alignment);
#endif
	}

	void job_slab_allocator::deallocate(void* ptr,
										std::size_t size,
										std::align_val_t align) noexcept
	{
		if (ptr == nullptr)
		{
			return;
		}
		const auto alignment = static_cast<std::size_t>(align);
#if THREAD_SLAB_BYPASS
		global_delete_sized_aligned(ptr, size, alignment);
#else
		if (size <= kJobSlabMaxObjectSize && alignment <= kJobSlabMaxAlignment)
		{
			free_slab_slot(ptr);
			return;
		}
		global_delete_sized_aligned(ptr, size, alignment);
#endif
	}

	auto job_slab_allocator::is_bypassed() noexcept -> bool
	{
#if THREAD_SLAB_BYPASS
		return true;
#else
		return false;
#endif
	}

	void job_slab_allocator::trim_thread_cache() noexcept
	{
#if !THREAD_SLAB_BYPASS
		if (tl_anchor.cache != nullptr)
		{
			tl_anchor.cache->trim();
		}
#endif
	}

	auto job_slab_allocator::get_stats() noexcept -> job_slab_stats
	{
#if THREAD_SLAB_BYPASS
		return {};
#else
		job_slab_stats stats;
		stats.slabs_created = g_stats.slabs_created.load(std::memory_order_relaxed);
		stats.slabs_destroyed = g_stats.slabs_destroyed.load(std::memory_order_relaxed);
		stats.active_slabs = g_stats.active_slabs.load(std::memory_order_relaxed);
		stats.fallback_allocations = g_stats.fallback_allocations.load(std::memory_order_relaxed);
		return stats;
#endif
	}
} // namespace kcenon::thread
