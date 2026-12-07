#pragma once

#include <cstdint>

namespace Wesd
{
    using i8 = std::int8_t;
    using i16 = std::int16_t;
    using i32 = std::int32_t;
    using i64 = std::int64_t;
    using ui8 = std::uint8_t;
    using ui16 = std::uint16_t;
    using ui32 = std::uint32_t;
    using ui64 = std::uint64_t;
    using f32 = float;
    using f64 = double;
    using real_t = float;
}

#ifndef WD_STATIC_ASSERT
#define WD_STATIC_ASSERT static_assert
#endif

#ifndef WD_INLINE
#define WD_INLINE inline
#endif

#ifndef WD_ALWAYS_INLINE
#define WD_ALWAYS_INLINE inline
#endif
