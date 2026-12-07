#pragma once

#include "wednesday/core/os/Memory.hpp"

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace Wesd
{
    template <typename T>
    class TypedAllocator
    {
    public:
        using SizeType = std::size_t;
        using ConstPointer = const T*;
        using ConstReference = const T&;
        using Pointer = T*;
        using Reference = T&;
        using ValueType = T;

        Pointer address(Reference p_value) noexcept { return &p_value; }
        ConstPointer address(ConstReference p_value) const noexcept { return &p_value; }

        Pointer allocate(SizeType p_bytes, ConstPointer* = nullptr)
        {
            void* memory = Memory::alloc_static(p_bytes, true);
            if (!memory && p_bytes != 0)
                throw std::bad_alloc();
            return static_cast<Pointer>(memory);
        }

        void free(Pointer p_block) noexcept
        {
            Memory::free_static(p_block, true);
        }

        void construct(Pointer p_ptr, ConstReference p_value)
        {
            ::new (static_cast<void*>(p_ptr)) T(p_value);
        }

        template <class... Args>
        void construct(Pointer p_ptr, Args&&... p_args)
        {
            ::new (static_cast<void*>(p_ptr)) T(std::forward<Args>(p_args)...);
        }

        void destroy(Pointer p_ptr) noexcept(std::is_nothrow_destructible_v<T>)
        {
            p_ptr->~T();
        }

        template <class... Args>
        Pointer new_allocation(Args&&... p_args)
        {
            Pointer memory = allocate(sizeof(T));
            try
            {
                construct(memory, std::forward<Args>(p_args)...);
            }
            catch (...)
            {
                free(memory);
                throw;
            }
            return memory;
        }

        void delete_allocation(Pointer p_allocation)
        {
            if (!p_allocation)
                return;
            destroy(p_allocation);
            free(p_allocation);
        }

        template <typename O>
        struct Rebind
        {
            using Other = TypedAllocator<O>;
        };
    };
}
