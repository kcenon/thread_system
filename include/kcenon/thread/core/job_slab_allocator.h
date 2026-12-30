// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file job_slab_allocator.h
 * @brief Thread-local slab allocator for fixed-size job objects.
 *
 * Eliminates cross-thread global heap allocator contention when producer
 * threads allocate high-frequency job objects and worker threads destroy them.
 *
 * Key design points:
 * - Fixed size classes (64 B, 128 B, 192 B, 256 B); larger or over-aligned
 *   requests fall back transparently to ::operator new / ::operator delete.
 * - 64 KiB aligned bump-reset slab pages allowing O(1) bit-mask lookup of the
 *   owning slab and linear sequential slot allocation without freelist chasing.
 * - Lock-free producer bump/reset path (zero atomics while allocating from the
 *   active slab; resets locally without atomics when all frees were local).
 * - Wait-free single atomic fetch_add on remote worker frees, plus race-free
 *   orphaned slab handoff when producer threads exit with in-flight jobs.
 * - Transparent compile-time bypass when THREAD_ENABLE_JOB_SLAB_ALLOCATOR == 0
 *   or under AddressSanitizer / MemorySanitizer.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <new>

#ifndef THREAD_ENABLE_JOB_SLAB_ALLOCATOR
#define THREAD_ENABLE_JOB_SLAB_ALLOCATOR 1
#endif

namespace kcenon::thread
{
	inline constexpr std::size_t kJobSlabPageSize = 65536;
	inline constexpr std::size_t kJobSlabMaxObjectSize = 256;
	inline constexpr std::size_t kJobSlabMaxAlignment = 256;

	/**
	 * @struct job_slab_stats
	 * @brief Diagnostic counters reported by @c job_slab_allocator::get_stats().
	 */
	struct job_slab_stats
	{
		std::uint64_t slabs_created{0};
		std::uint64_t slabs_destroyed{0};
		std::uint64_t active_slabs{0};
		std::uint64_t fallback_allocations{0};
	};

	/**
	 * @class job_slab_allocator
	 * @brief Cross-thread friendly thread-local slab pool for job allocations.
	 */
	class job_slab_allocator
	{
	public:
		[[nodiscard]] static auto allocate(std::size_t size) -> void*;
		[[nodiscard]] static auto allocate(std::size_t size, std::align_val_t align) -> void*;
		[[nodiscard]] static auto allocate_nothrow(std::size_t size) noexcept -> void*;
		[[nodiscard]] static auto allocate_nothrow(std::size_t size, std::align_val_t align) noexcept
			-> void*;

		static void deallocate(void* ptr) noexcept;
		static void deallocate(void* ptr, std::size_t size) noexcept;
		static void deallocate(void* ptr, std::align_val_t align) noexcept;
		static void deallocate(void* ptr, std::size_t size, std::align_val_t align) noexcept;

		[[nodiscard]] static auto is_bypassed() noexcept -> bool;
		static void trim_thread_cache() noexcept;
		[[nodiscard]] static auto get_stats() noexcept -> job_slab_stats;
	};
} // namespace kcenon::thread

/**
 * @brief Declares class-specific operator new/delete overloads for extensible job classes.
 *
 * Designed for non-final classes (such as callback_job) where derived subclasses
 * may exceed kJobSlabMaxObjectSize or kJobSlabMaxAlignment.
 * Sized deallocation avoids slab-registry lookups on normal destruction paths,
 * while unsized/aligned nothrow overloads fall back safely via the slab registry.
 */
#define KCENON_THREAD_DEFINE_SLAB_OPERATORS()                                                        \
	[[nodiscard]] static auto operator new(std::size_t size) -> void*                                \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate(size);                                 \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t size, const std::nothrow_t&) noexcept         \
		-> void*                                                                                     \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate_nothrow(size);                         \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t size, std::align_val_t align) -> void*        \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate(size, align);                          \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t size,                                         \
										   std::align_val_t align,                                   \
										   const std::nothrow_t&) noexcept -> void*                  \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate_nothrow(size, align);                  \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t, void* ptr) noexcept -> void*                 \
	{                                                                                                \
		return ptr;                                                                                  \
	}                                                                                                \
	static void operator delete(void* ptr, std::size_t size) noexcept                                \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, size);                                 \
	}                                                                                                \
	static void operator delete(void* ptr, const std::nothrow_t&) noexcept                           \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr);                                       \
	}                                                                                                \
	static void operator delete(void* ptr, std::align_val_t align) noexcept                          \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, align);                                \
	}                                                                                                \
	static void operator delete(void* ptr, std::size_t size, std::align_val_t align) noexcept        \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, size, align);                          \
	}                                                                                                \
	static void operator delete(void* ptr,                                                           \
								std::align_val_t align,                                              \
								const std::nothrow_t&) noexcept                                      \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, align);                                \
	}                                                                                                \
	static void operator delete(void*, void*) noexcept                                               \
	{                                                                                                \
	}

/**
 * @brief Declares class-specific operator new/delete overloads for final template job types.
 *
 * Because the class is final, sizeof(SelfType) and alignof(SelfType) are known at
 * compile time on every deallocation overload, eliminating registry lookups even on
 * nothrow constructor unwind or unsized aligned delete.
 */
#define KCENON_THREAD_DEFINE_FINAL_SLAB_OPERATORS(SelfType)                                          \
	[[nodiscard]] static auto operator new(std::size_t size) -> void*                                \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate(size);                                 \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t size, const std::nothrow_t&) noexcept         \
		-> void*                                                                                     \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate_nothrow(size);                         \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t size, std::align_val_t align) -> void*        \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate(size, align);                          \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t size,                                         \
										   std::align_val_t align,                                   \
										   const std::nothrow_t&) noexcept -> void*                  \
	{                                                                                                \
		return ::kcenon::thread::job_slab_allocator::allocate_nothrow(size, align);                  \
	}                                                                                                \
	[[nodiscard]] static auto operator new(std::size_t, void* ptr) noexcept -> void*                 \
	{                                                                                                \
		return ptr;                                                                                  \
	}                                                                                                \
	static void operator delete(void* ptr, std::size_t size) noexcept                                \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, size);                                 \
	}                                                                                                \
	static void operator delete(void* ptr, const std::nothrow_t&) noexcept                           \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, sizeof(SelfType));                     \
	}                                                                                                \
	static void operator delete(void* ptr, std::align_val_t align) noexcept                          \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, sizeof(SelfType), align);              \
	}                                                                                                \
	static void operator delete(void* ptr, std::size_t size, std::align_val_t align) noexcept        \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, size, align);                          \
	}                                                                                                \
	static void operator delete(void* ptr,                                                           \
								std::align_val_t align,                                              \
								const std::nothrow_t&) noexcept                                      \
	{                                                                                                \
		::kcenon::thread::job_slab_allocator::deallocate(ptr, sizeof(SelfType), align);              \
	}                                                                                                \
	static void operator delete(void*, void*) noexcept                                               \
	{                                                                                                \
	}
