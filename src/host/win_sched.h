#pragma once
#ifdef _WIN32
#include <cstdlib>

namespace winsched {
extern "C" {
__declspec(dllimport) void* __stdcall GetCurrentProcess();
__declspec(dllimport) void* __stdcall GetCurrentThread();
__declspec(dllimport) int __stdcall SetThreadPriority(void*, int);
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);
__declspec(dllimport) void* __stdcall LoadLibraryA(const char*);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
}
struct PowerThrottling {
    unsigned long version, control_mask, state_mask;
};
inline bool old() {
    static const bool o = getenv("AK_WIN_SCHED_OLD") && atoi(getenv("AK_WIN_SCHED_OLD")) != 0;
    return o;
}
inline void thread(int prio) {
    if (old()) return;
    using SetInfo = int(__stdcall*)(void*, int, void*, unsigned long);
    static const SetInfo set = (SetInfo)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetThreadInformation");
    if (set) {
        PowerThrottling p{1, 1, 0};
        set(GetCurrentThread(), 3 , &p, sizeof p);
    }
    if (prio) SetThreadPriority(GetCurrentThread(), prio);
}
inline void process() {
    if (old()) return;
    using SetInfo = int(__stdcall*)(void*, int, void*, unsigned long);
    if (const SetInfo set = (SetInfo)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation")) {
        PowerThrottling p{1, 1, 0};
        set(GetCurrentProcess(), 4 , &p, sizeof p);
    }
    thread(0);
    using AvSet = void*(__stdcall*)(const wchar_t*, unsigned long*);
    if (void* avrt = LoadLibraryA("avrt.dll"))
        if (const AvSet av = (AvSet)GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW")) {
            unsigned long task = 0;
            av(L"Games", &task);
        }
}
}
#endif
