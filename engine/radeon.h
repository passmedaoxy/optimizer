// radeon.h: Talking to the Radeon driver's settings DLL (amdadlx64.dll, installed with AMD's
// driver). Optimizer's own declarations of the few calls it makes, nothing more: the two
// functions the DLL exports, and where each call sits in the objects it hands back. Those
// positions are interoperability facts (read off the compiler's class layout); no AMD SDK
// file is used, included or shipped.
#pragma once
#include <cstdint>

namespace radeon {

using Result = int32_t;
constexpr Result OK = 0;
constexpr uint64_t VERSION = 0x000200000000007DULL;   // the interface version these positions match
constexpr const char* INITIALIZE = "ADLXInitialize";
constexpr const char* TERMINATE = "ADLXTerminate";

// Calls Optimizer never makes are kept as placeholders, so the ones it does make sit at
// the position the driver expects. Each placeholder is one entry; none is ever called.
#define RADEON_UNUSED(n) virtual void unused_##n() = 0

// Everything the driver hands back, except the system object, starts with these three.
struct Object {
    virtual long Acquire() = 0;
    virtual long Release() = 0;
    virtual Result QueryInterface(const wchar_t* id, void** out) = 0;
};

struct Gpu : Object {
    RADEON_UNUSED(3); RADEON_UNUSED(4); RADEON_UNUSED(5); RADEON_UNUSED(6); RADEON_UNUSED(7);
    RADEON_UNUSED(8); RADEON_UNUSED(9); RADEON_UNUSED(10); RADEON_UNUSED(11); RADEON_UNUSED(12);
    RADEON_UNUSED(13); RADEON_UNUSED(14); RADEON_UNUSED(15); RADEON_UNUSED(16); RADEON_UNUSED(17);
    virtual Result UniqueId(int32_t* id) = 0;                       // 18
};

struct GpuList : Object {
    virtual uint32_t Size() = 0;                                    // 3
    RADEON_UNUSED(4); RADEON_UNUSED(5); RADEON_UNUSED(6); RADEON_UNUSED(7);
    RADEON_UNUSED(8); RADEON_UNUSED(9); RADEON_UNUSED(10);
    virtual Result At(uint32_t index, Gpu** gpu) = 0;               // 11
};

struct AntiLag : Object {
    virtual Result IsSupported(bool* supported) = 0;                // 3
    virtual Result IsEnabled(bool* enabled) = 0;                    // 4
    virtual Result SetEnabled(bool enable) = 0;                     // 5
};

struct Chill : Object {
    RADEON_UNUSED(3);
    virtual Result IsEnabled(bool* enabled) = 0;                    // 4
};

struct Settings3D : Object {
    virtual Result GetAntiLag(Gpu* gpu, AntiLag** out) = 0;         // 3
    virtual Result GetChill(Gpu* gpu, Chill** out) = 0;             // 4
};

// The system object has no Acquire / Release: the driver owns it until TERMINATE.
struct System {
    RADEON_UNUSED(0);
    virtual Result GetGPUs(GpuList** out) = 0;                      // 1
    RADEON_UNUSED(2); RADEON_UNUSED(3); RADEON_UNUSED(4); RADEON_UNUSED(5); RADEON_UNUSED(6);
    virtual Result Get3DSettingsServices(Settings3D** out) = 0;     // 7
};

#undef RADEON_UNUSED

using InitializeFn = Result (*)(uint64_t version, System** system);
using TerminateFn = Result (*)();

}   // namespace radeon
