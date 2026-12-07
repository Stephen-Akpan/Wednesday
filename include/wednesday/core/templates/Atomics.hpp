#pragma once

#include "wednesday/core/Typedefs.hpp"

#include <atomic>
#include <type_traits>

namespace Wesd
{
    template <typename T>
    class AtomicNumber
    {
        static_assert(std::is_integral_v<T>, "AtomicNumber requires an integral type");

    public:
        explicit AtomicNumber(T p_value = static_cast<T>(0)) noexcept
            : m_value(p_value)
        {
        }

        void set(T p_value) noexcept
        {
            m_value.store(p_value, std::memory_order_release);
        }

        T get() const noexcept
        {
            return m_value.load(std::memory_order_acquire);
        }

        T increment() noexcept
        {
            return m_value.fetch_add(1, std::memory_order_acq_rel) + 1;
        }

        T post_increment() noexcept
        {
            return m_value.fetch_add(1, std::memory_order_acq_rel);
        }

        T decrement() noexcept
        {
            return m_value.fetch_sub(1, std::memory_order_acq_rel) - 1;
        }

        T post_decrement() noexcept
        {
            return m_value.fetch_sub(1, std::memory_order_acq_rel);
        }

        T add(T p_value) noexcept
        {
            return m_value.fetch_add(p_value, std::memory_order_acq_rel) + p_value;
        }

        T post_add(T p_value) noexcept
        {
            return m_value.fetch_add(p_value, std::memory_order_acq_rel);
        }

        T sub(T p_value) noexcept
        {
            return m_value.fetch_sub(p_value, std::memory_order_acq_rel) - p_value;
        }

        T post_sub(T p_value) noexcept
        {
            return m_value.fetch_sub(p_value, std::memory_order_acq_rel);
        }

        T exchange_if_greater(T p_value) noexcept
        {
            T current = m_value.load(std::memory_order_acquire);
            while (current < p_value &&
                !m_value.compare_exchange_weak(
                    current, p_value, std::memory_order_acq_rel,
                    std::memory_order_acquire))
            {
            }
            return current < p_value ? p_value : current;
        }

        T conditional_increment() noexcept
        {
            T current = m_value.load(std::memory_order_acquire);
            while (current != 0)
            {
                if (m_value.compare_exchange_weak(
                        current, current + 1, std::memory_order_acq_rel,
                        std::memory_order_acquire))
                {
                    return current + 1;
                }
            }
            return 0;
        }

    private:
        std::atomic<T> m_value;
    };

    class AtomicFlag
    {
    public:
        explicit AtomicFlag(bool p_value = false) noexcept
            : m_flag(p_value)
        {
        }

        bool is_set() const noexcept
        {
            return m_flag.load(std::memory_order_acquire);
        }

        void set() noexcept
        {
            m_flag.store(true, std::memory_order_release);
        }

        void clear() noexcept
        {
            m_flag.store(false, std::memory_order_release);
        }

        void set_to(bool p_value) noexcept
        {
            m_flag.store(p_value, std::memory_order_release);
        }

    private:
        std::atomic_bool m_flag{ false };
    };
}
