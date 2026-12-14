#pragma once

namespace Wesd::platform
{
    struct NativeWindowHandle
    {
#if defined(_WIN32)
        void* window = nullptr;
#elif defined(__linux__)
        void* display = nullptr;
        unsigned long window = 0;
#endif
    };
} // namespace Wesd::platform
