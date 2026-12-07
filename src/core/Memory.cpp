#include "wednesday/core/os/Memory.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

namespace Wesd
{
    namespace
    {
        struct alignas(std::max_align_t) BlockHeader
        {
            void* allocation = nullptr;
            std::size_t requested_bytes = 0;
            std::size_t alignment = 0;
            std::uint64_t marker = 0;
        };

        constexpr std::uint64_t block_marker = 0x574553444D454D31ULL;
        std::atomic<std::uint64_t> live_bytes{ 0 };
        std::atomic<std::uint64_t> maximum_live_bytes{ 0 };

        std::size_t requested_alignment(bool p_pad_align) noexcept
        {
            const std::size_t base_alignment = alignof(std::max_align_t);
            if (!p_pad_align)
                return base_alignment;
            return std::max(base_alignment, static_cast<std::size_t>(PAD_ALIGN));
        }

        void* allocate_block(std::size_t p_bytes, std::size_t p_alignment) noexcept
        {
            if (p_bytes == 0)
                return nullptr;
            if (p_bytes > std::numeric_limits<std::size_t>::max() -
                    sizeof(BlockHeader) - (p_alignment - 1))
            {
                return nullptr;
            }

            const std::size_t total_bytes =
                p_bytes + sizeof(BlockHeader) + p_alignment - 1;
            void* allocation = std::malloc(total_bytes);
            if (!allocation)
                return nullptr;

            const std::uintptr_t start =
                reinterpret_cast<std::uintptr_t>(allocation) + sizeof(BlockHeader);
            const std::uintptr_t aligned =
                (start + p_alignment - 1) / p_alignment * p_alignment;
            auto* header = reinterpret_cast<BlockHeader*>(aligned) - 1;
            ::new (static_cast<void*>(header)) BlockHeader{
                allocation, p_bytes, p_alignment, block_marker
            };
            return reinterpret_cast<void*>(aligned);
        }

        BlockHeader* block_header(void* p_memory) noexcept
        {
            return reinterpret_cast<BlockHeader*>(p_memory) - 1;
        }

        void release_block(void* p_memory) noexcept
        {
            BlockHeader* header = block_header(p_memory);
            if (header->marker != block_marker)
                return;
            void* allocation = header->allocation;
            header->marker = 0;
            std::free(allocation);
        }

        void update_peak(std::uint64_t p_current) noexcept
        {
            std::uint64_t peak = maximum_live_bytes.load(std::memory_order_relaxed);
            while (peak < p_current &&
                !maximum_live_bytes.compare_exchange_weak(
                    peak, p_current, std::memory_order_relaxed,
                    std::memory_order_relaxed))
            {
            }
        }
    }

    void* Memory::alloc_static(std::size_t p_bytes, bool p_pad_align) noexcept
    {
        void* memory = allocate_block(p_bytes, requested_alignment(p_pad_align));
        if (!memory)
            return nullptr;
        const std::uint64_t previous =
            live_bytes.fetch_add(p_bytes, std::memory_order_relaxed);
        update_peak(previous + p_bytes);
        return memory;
    }

    void* Memory::realloc_static(
        void* p_memory,
        std::size_t p_bytes,
        bool p_pad_align) noexcept
    {
        if (!p_memory)
            return alloc_static(p_bytes, p_pad_align);
        if (p_bytes == 0)
        {
            free_static(p_memory, p_pad_align);
            return nullptr;
        }

        BlockHeader* old_header = block_header(p_memory);
        if (old_header->marker != block_marker)
            return nullptr;

        const std::size_t old_bytes = old_header->requested_bytes;
        const std::size_t alignment = std::max(
            old_header->alignment, requested_alignment(p_pad_align));
        void* replacement = allocate_block(p_bytes, alignment);
        if (!replacement)
            return nullptr;

        std::memcpy(replacement, p_memory, std::min(old_bytes, p_bytes));
        release_block(p_memory);
        if (p_bytes >= old_bytes)
        {
            const std::uint64_t difference = p_bytes - old_bytes;
            const std::uint64_t previous =
                live_bytes.fetch_add(difference, std::memory_order_relaxed);
            update_peak(previous + difference);
        }
        else
            live_bytes.fetch_sub(old_bytes - p_bytes, std::memory_order_relaxed);
        return replacement;
    }

    void Memory::free_static(void* p_ptr, bool) noexcept
    {
        if (!p_ptr)
            return;

        BlockHeader* header = block_header(p_ptr);
        if (header->marker != block_marker)
            return;
        const std::size_t bytes = header->requested_bytes;
        release_block(p_ptr);
        live_bytes.fetch_sub(bytes, std::memory_order_relaxed);
    }

    ui64 Memory::get_mem_available() noexcept
    {
        return std::numeric_limits<ui64>::max();
    }

    ui64 Memory::get_mem_usage() noexcept
    {
        return live_bytes.load(std::memory_order_relaxed);
    }

    ui64 Memory::get_mem_max_usage() noexcept
    {
        return maximum_live_bytes.load(std::memory_order_relaxed);
    }

    _GlobalNil::_GlobalNil()
    {
        left = this;
        right = this;
        parent = this;
    }

    _GlobalNil _GlobalNilClass::_nil;
}

void* operator new(std::size_t p_size, const char* p_description)
{
    (void)p_description;
    if (void* memory = Wesd::Memory::alloc_static(p_size))
        return memory;
    throw std::bad_alloc();
}

void operator delete(void* p_memory, const char*) noexcept
{
    Wesd::Memory::free_static(p_memory);
}

void* operator new(std::size_t p_size, void* (*p_allocator)(std::size_t))
{
    if (!p_allocator)
        throw std::bad_alloc();
    if (void* memory = p_allocator(p_size))
        return memory;
    throw std::bad_alloc();
}

void* operator new(
    std::size_t,
    void* p_memory,
    std::uint64_t,
    const char*)
{
    return p_memory;
}
