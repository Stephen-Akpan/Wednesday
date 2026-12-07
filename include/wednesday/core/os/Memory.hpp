#pragma once

#include "wednesday/core/Typedefs.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <type_traits>
#include <utility>

#ifndef PAD_ALIGN
#define PAD_ALIGN 16
#endif

namespace Wesd
{
    namespace memory_detail
    {
        struct ArrayHeader
        {
            void* allocation;
            std::size_t count;
        };
    }

    class Memory
    {
    public:
        static void* alloc_static(std::size_t p_bytes, bool p_pad_align = false) noexcept;
        static void* realloc_static(
            void* p_memory,
            std::size_t p_bytes,
            bool p_pad_align = false) noexcept;
        static void free_static(void* p_ptr, bool p_pad_align = false) noexcept;

        static ui64 get_mem_available() noexcept;
        static ui64 get_mem_usage() noexcept;
        static ui64 get_mem_max_usage() noexcept;

    };

    class DefaultAllocator
    {
    public:
        static void* allocate(ui64 p_bytes) noexcept
        {
            return Memory::alloc_static(static_cast<std::size_t>(p_bytes), false);
        }

        static void free(void* p_ptr) noexcept
        {
            Memory::free_static(p_ptr, false);
        }
    };

    inline void postinitialize_handler(void*) noexcept
    {
    }

    template <class T>
    T* post_initialize(T* p_object) noexcept
    {
        postinitialize_handler(p_object);
        return p_object;
    }

    inline bool predelete_handler(void*) noexcept
    {
        return true;
    }

    template <class T>
    void memdelete(T* p_object) noexcept(std::is_nothrow_destructible_v<T>)
    {
        if (!p_object || !predelete_handler(p_object))
            return;
        if constexpr (!std::is_trivially_destructible_v<T>)
            p_object->~T();
        Memory::free_static(p_object, false);
    }

    template <class T, class Allocator>
    void memdelete_allocator(T* p_object)
    {
        if (!p_object || !predelete_handler(p_object))
            return;
        if constexpr (!std::is_trivially_destructible_v<T>)
            p_object->~T();
        Allocator allocator;
        allocator.free(p_object);
    }

    template <class Allocator, class Pointer, class Constructor>
    Pointer memnew_allocator_template(Constructor&& p_construct)
    {
        using T = std::remove_pointer_t<Pointer>;
        Allocator allocator;
        void* storage = Allocator::allocate(sizeof(T));
        if (!storage)
            throw std::bad_alloc();
        try
        {
            Pointer object = p_construct(storage);
            return post_initialize(object);
        }
        catch (...)
        {
            allocator.free(storage);
            throw;
        }
    }

    template <typename T>
    T* memnew_arr_template(std::size_t p_elements)
    {
        if (p_elements == 0)
            return nullptr;
        using ArrayHeader = memory_detail::ArrayHeader;
        if (p_elements > (std::numeric_limits<std::size_t>::max() -
                sizeof(ArrayHeader) - alignof(T) + 1) / sizeof(T))
        {
            throw std::bad_array_new_length();
        }

        const std::size_t bytes =
            p_elements * sizeof(T) + sizeof(ArrayHeader) + alignof(T) - 1;
        void* allocation = Memory::alloc_static(bytes, true);
        if (!allocation)
            throw std::bad_alloc();

        const std::uintptr_t start =
            reinterpret_cast<std::uintptr_t>(allocation) + sizeof(ArrayHeader);
        const std::uintptr_t aligned =
            (start + alignof(T) - 1) / alignof(T) * alignof(T);
        T* elements = reinterpret_cast<T*>(aligned);
        auto* header = reinterpret_cast<ArrayHeader*>(elements) - 1;
        ::new (static_cast<void*>(header)) ArrayHeader{ allocation, p_elements };

        std::size_t constructed = 0;
        try
        {
            if constexpr (!std::is_trivially_default_constructible_v<T>)
            {
                for (; constructed < p_elements; ++constructed)
                    ::new (static_cast<void*>(elements + constructed)) T;
            }
        }
        catch (...)
        {
            while (constructed > 0)
                elements[--constructed].~T();
            Memory::free_static(allocation, true);
            throw;
        }
        return elements;
    }

    template <typename T>
    std::size_t memarr_len(const T* p_elements) noexcept
    {
        if (!p_elements)
            return 0;
        using ArrayHeader = memory_detail::ArrayHeader;
        return (reinterpret_cast<const ArrayHeader*>(p_elements) - 1)->count;
    }

    template <typename T>
    void memdelete_arr(T* p_elements) noexcept(std::is_nothrow_destructible_v<T>)
    {
        if (!p_elements)
            return;
        using ArrayHeader = memory_detail::ArrayHeader;
        auto* header = reinterpret_cast<ArrayHeader*>(p_elements) - 1;
        const std::size_t count = header->count;
        void* allocation = header->allocation;
        if constexpr (!std::is_trivially_destructible_v<T>)
        {
            for (std::size_t index = count; index > 0; --index)
                p_elements[index - 1].~T();
        }
        Memory::free_static(allocation, true);
    }

    struct _GlobalNil
    {
        i32 color = 1;
        _GlobalNil* right = nullptr;
        _GlobalNil* left = nullptr;
        _GlobalNil* parent = nullptr;

        _GlobalNil();
    };

    struct _GlobalNilClass
    {
        static _GlobalNil _nil;
    };
}

void* operator new(std::size_t p_size, const char* p_description);
void operator delete(void* p_memory, const char* p_description) noexcept;
void* operator new(std::size_t p_size, void* (*p_allocator)(std::size_t));
void* operator new(
    std::size_t p_size,
    void* p_memory,
    std::uint64_t p_check,
    const char* p_description);

#define memalloc(m_size) Wesd::Memory::alloc_static((m_size), false)
#define memrealloc(m_mem, m_size) Wesd::Memory::realloc_static((m_mem), (m_size), false)
#define memfree(m_mem) Wesd::Memory::free_static((m_mem), false)
#define memalloc_aligned(m_size) Wesd::Memory::alloc_static((m_size), true)
#define memrealloc_aligned(m_mem, m_size) Wesd::Memory::realloc_static((m_mem), (m_size), true)
#define memfree_aligned(m_mem) Wesd::Memory::free_static((m_mem), true)
#define memnew(m_class) Wesd::post_initialize(new ("") m_class)
#define memnew_allocator(m_class, m_allocator) \
    Wesd::memnew_allocator_template<m_allocator, decltype(new m_class)>( \
        [&](void* m_storage) { return ::new (m_storage) m_class; })
#define memnew_placement(m_placement, m_class) \
    Wesd::post_initialize(new (m_placement) m_class)
#define memnew_arr(m_class, m_count) Wesd::memnew_arr_template<m_class>(m_count)
