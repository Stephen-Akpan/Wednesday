#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/core/os/Memory.hpp"
#include "wednesday/core/os/TypedAllocator.hpp"
#include "wednesday/core/templates/Atomics.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <thread>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        struct Tracked
        {
            explicit Tracked(int p_value = 0)
                : value(p_value)
            {
                const int attempt = ++construction_attempts;
                if (throw_on_construction.load() && attempt == 3)
                    throw std::runtime_error("construction failure");
                ++constructed;
            }

            ~Tracked()
            {
                ++destroyed;
            }

            int value;
            static std::atomic<int> construction_attempts;
            static std::atomic<int> constructed;
            static std::atomic<int> destroyed;
            static std::atomic<bool> throw_on_construction;
        };

        struct alignas(64) OverAligned
        {
            OverAligned() { ++Tracked::constructed; }
            ~OverAligned() { ++Tracked::destroyed; }
            std::uint8_t values[64]{};
        };

        std::atomic<int> Tracked::construction_attempts{ 0 };
        std::atomic<int> Tracked::constructed{ 0 };
        std::atomic<int> Tracked::destroyed{ 0 };
        std::atomic<bool> Tracked::throw_on_construction{ false };

        void allocator_tracks_bytes_and_preserves_alignment(const TestOptions&)
        {
            const std::uint64_t initial_usage = Memory::get_mem_usage();
            auto* bytes = static_cast<std::uint8_t*>(Memory::alloc_static(13, true));
            require(bytes != nullptr, "allocation returned null for a small request");
            require(reinterpret_cast<std::uintptr_t>(bytes) % PAD_ALIGN == 0,
                "aligned allocation did not meet PAD_ALIGN");
            require(Memory::get_mem_usage() == initial_usage + 13,
                "allocation accounting did not track requested bytes");
            for (std::size_t index = 0; index < 13; ++index)
                bytes[index] = static_cast<std::uint8_t>(index + 7);

            auto* resized = static_cast<std::uint8_t*>(
                Memory::realloc_static(bytes, 31, false));
            require(resized != nullptr, "successful reallocation returned null");
            require(reinterpret_cast<std::uintptr_t>(resized) % PAD_ALIGN == 0,
                "reallocation lost the original block alignment");
            require(Memory::get_mem_usage() == initial_usage + 31,
                "reallocation accounting did not update requested bytes");
            for (std::size_t index = 0; index < 13; ++index)
                require(resized[index] == index + 7,
                    "reallocation did not preserve the old block contents");
            require(Memory::get_mem_max_usage() >= initial_usage + 31,
                "high-water allocation counter did not advance");
            Memory::free_static(resized, false);
            require(Memory::get_mem_usage() == initial_usage,
                "free did not restore the live-byte counter");
        }

        void failed_reallocation_preserves_original_block(const TestOptions&)
        {
            const std::uint64_t initial_usage = Memory::get_mem_usage();
            auto* bytes = static_cast<std::uint8_t*>(Memory::alloc_static(8));
            require(bytes != nullptr, "source allocation failed");
            bytes[0] = 0xA5;
            const std::uint64_t usage_before_failure = Memory::get_mem_usage();

            void* resized = Memory::realloc_static(
                bytes, std::numeric_limits<std::size_t>::max(), true);
            require(resized == nullptr, "overflowing reallocation unexpectedly succeeded");
            require(bytes[0] == 0xA5,
                "failed reallocation damaged the original allocation");
            require(Memory::get_mem_usage() == usage_before_failure,
                "failed reallocation changed live-byte accounting");

            Memory::free_static(bytes);
            require(Memory::get_mem_usage() == initial_usage,
                "free after failed reallocation leaked accounting");
        }

        void zero_sized_memory_operations_are_well_defined(const TestOptions&)
        {
            const std::uint64_t initial_usage = Memory::get_mem_usage();
            require(Memory::alloc_static(0) == nullptr,
                "zero-byte allocation did not return null");
            void* memory = Memory::alloc_static(12, true);
            require(memory != nullptr, "allocation for zero-size reallocation failed");
            require(Memory::realloc_static(memory, 0, true) == nullptr,
                "zero-size reallocation did not return null");
            require(Memory::get_mem_usage() == initial_usage,
                "zero-size reallocation did not release its source block");
            require(Memory::realloc_static(nullptr, 0) == nullptr,
                "null zero-size reallocation did not return null");
        }

        void legacy_typed_allocator_uses_byte_counts(const TestOptions&)
        {
            TypedAllocator<Tracked> allocator;
            const std::uint64_t initial_usage = Memory::get_mem_usage();
            Tracked* values = allocator.allocate(sizeof(Tracked) * 3);
            require(values != nullptr, "typed allocator returned null");
            require(reinterpret_cast<std::uintptr_t>(values) % alignof(Tracked) == 0,
                "typed allocator did not satisfy object alignment");
            require(Memory::get_mem_usage() == initial_usage + sizeof(Tracked) * 3,
                "typed allocator changed the legacy byte-count contract");
            allocator.free(values);
            require(Memory::get_mem_usage() == initial_usage,
                "typed allocator free did not restore accounting");
        }

        void allocator_array_helpers_construct_and_destroy(const TestOptions&)
        {
            Tracked::constructed = 0;
            Tracked::destroyed = 0;
            Tracked::throw_on_construction = false;
            OverAligned* values = memnew_arr(OverAligned, 4);
            require(values != nullptr && memarr_len(values) == 4,
                "legacy array helper returned an invalid array");
            require(reinterpret_cast<std::uintptr_t>(values) % alignof(OverAligned) == 0,
                "array helper did not meet over-aligned element requirements");
            require(Tracked::constructed == 4,
                "array helper did not construct all elements");
            memdelete_arr(values);
            require(Tracked::destroyed == 4,
                "array helper did not destroy all elements");
            require(memarr_len(static_cast<Tracked*>(nullptr)) == 0,
                "null array length was not zero");
        }

        void array_construction_failure_cleans_up(const TestOptions&)
        {
            Tracked::constructed = 0;
            Tracked::destroyed = 0;
            Tracked::construction_attempts = 0;
            Tracked::throw_on_construction = true;
            bool failure_reported = false;
            try
            {
                (void)memnew_arr(Tracked, 5);
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }
            Tracked::throw_on_construction = false;
            require(failure_reported, "array element construction failure was hidden");
            require(Tracked::constructed == 2 && Tracked::destroyed == 2,
                "array construction failure did not destroy the constructed prefix");
        }

        void custom_new_macros_keep_legacy_spelling(const TestOptions&)
        {
            const std::uint64_t initial_usage = Memory::get_mem_usage();
            Tracked* direct = memnew(Tracked(7));
            require(direct->value == 7, "memnew did not construct the requested value");
            memdelete(direct);
            require(Memory::get_mem_usage() == initial_usage,
                "memdelete did not free memnew storage");

            Tracked* pooled = memnew_allocator(Tracked, DefaultAllocator);
            memdelete(pooled);
            require(Memory::get_mem_usage() == initial_usage,
                "allocator macro did not pair with the legacy memory API");

            Tracked::construction_attempts = 2;
            Tracked::throw_on_construction = true;
            bool constructor_failure_reported = false;
            try
            {
                (void)memnew_allocator(Tracked, DefaultAllocator);
            }
            catch (const std::runtime_error&)
            {
                constructor_failure_reported = true;
            }
            Tracked::throw_on_construction = false;
            require(constructor_failure_reported,
                "allocator-backed construction failure was hidden");
            require(Memory::get_mem_usage() == initial_usage,
                "allocator-backed construction failure leaked its allocation");
        }

        void cross_thread_free_updates_accounting(const TestOptions&)
        {
            const std::uint64_t initial_usage = Memory::get_mem_usage();
            void* memory = Memory::alloc_static(128, true);
            require(memory != nullptr, "cross-thread source allocation failed");

            std::thread worker([memory]()
            {
                Memory::free_static(memory, false);
            });
            worker.join();
            require(Memory::get_mem_usage() == initial_usage,
                "cross-thread free did not restore live-byte accounting");
        }

        void legacy_atomic_operations_remain_available(const TestOptions&)
        {
            AtomicNumber<std::uint64_t> number(2);
            require(number.increment() == 3 && number.post_increment() == 3 &&
                number.get() == 4, "AtomicNumber increment semantics changed");
            require(number.add(5) == 9 && number.post_sub(4) == 9 &&
                number.get() == 5, "AtomicNumber arithmetic semantics changed");
            require(number.exchange_if_greater(12) == 12 &&
                number.exchange_if_greater(7) == 12,
                "AtomicNumber maximum update semantics changed");
            require(number.conditional_increment() == 13,
                "AtomicNumber conditional increment failed for a non-zero value");

            number.set(0);
            require(number.conditional_increment() == 0 && number.get() == 0,
                "AtomicNumber conditional increment revived a zero value");
            AtomicFlag flag;
            require(!flag.is_set(), "AtomicFlag did not start cleared");
            flag.set();
            require(flag.is_set(), "AtomicFlag set was not observed");
            flag.clear();
            require(!flag.is_set(), "AtomicFlag clear was not observed");
        }
    }

    void register_memory_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "memory", "allocation-accounting", allocator_tracks_bytes_and_preserves_alignment });
        r_tests.push_back({ "memory", "realloc-failure", failed_reallocation_preserves_original_block });
        r_tests.push_back({ "memory", "zero-size", zero_sized_memory_operations_are_well_defined });
        r_tests.push_back({ "memory", "typed-allocator", legacy_typed_allocator_uses_byte_counts });
        r_tests.push_back({ "memory", "array-lifecycle", allocator_array_helpers_construct_and_destroy });
        r_tests.push_back({ "memory", "array-construction-failure", array_construction_failure_cleans_up });
        r_tests.push_back({ "memory", "legacy-new-macros", custom_new_macros_keep_legacy_spelling });
        r_tests.push_back({ "memory", "cross-thread-free", cross_thread_free_updates_accounting });
        r_tests.push_back({ "memory", "atomic-compatibility", legacy_atomic_operations_remain_available });
    }
}
