// Precompiled header for the engine: Windows, the standard library and json.hpp
// are compiled once instead of in every module. Every engine .cpp includes it first.
#pragma once


#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#pragma warning(disable: 4005)  // macro redefinition
#undef  _WIN32_WINNT
#define _WIN32_WINNT 0x0A00  // Windows 10+ required for CPU Sets, SetProcessInformation
#pragma warning(default: 4005)  // restore

#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <shobjidl.h>
#include <winioctl.h>       // DISK_CACHE_INFORMATION, IOCTL_DISK_*
#include <setupapi.h>      // SetupDiGetClassDevsW (hot-plug monitor)
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "pdh.lib")
#include <pdh.h>
#include <dxgi.h>
#pragma comment(lib, "dxgi.lib")
#include <pdhmsg.h>
#include <powrprof.h>
#include <wlanapi.h>
#include <winhttp.h>
#include <DbgHelp.h>   // types only: MiniDumpWriteDump is loaded at crash time
#pragma comment(lib, "winhttp.lib")
#include <evntrace.h>
#include <evntcons.h>
#include <deque>
#pragma comment(lib, "powrprof.lib")
#include <processthreadsapi.h> // SetProcessInformation, PROCESS_INFORMATION_CLASS
#include <winternl.h>          // NtSetSystemInformation

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <deque>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>
#include <chrono>
#include <filesystem>
#include <ctime>
#include <cassert>
#include <condition_variable>

#pragma warning(push, 0)  // suppress all warnings from json.hpp
#include "json.hpp"
#pragma warning(pop)

#include "../resources/resource.h"  // IDI_APPICON (application/tray icon)
#include "../ui/ui.h"        // the ImGui window (ui.cpp) and the bridge it calls back into

// Suppress MSVC static analysis warnings that are false positives
// or come from third-party headers (nlohmann/json)
#pragma warning(disable: 26495) // uninitialized member (json internal)
#pragma warning(disable: 26494) // variable uninitialized (json internal)
#pragma warning(disable: 26110) // caller failing to hold lock (false positive on lock_guard)
#pragma warning(disable: 26111) // releasing unheld lock
#pragma warning(disable: 26115) // releasing unheld lock (false positive on lock_guard)
#pragma warning(disable: 26117) // releasing unheld lock in function
#pragma warning(disable: 26819) // unannotated fallthrough
#pragma warning(disable: 26818) // switch statement does not cover all cases
#pragma warning(disable: 26816) // nodiscard return value ignored
#pragma warning(disable: 6031)  // return value of sscanf ignored
#pragma warning(disable: 4210)  // static function declared at file scope
#pragma warning(disable: 4505)  // unreferenced function removed
#pragma warning(disable: 4514)  // unreferenced inline function removed
using json = nlohmann::json;
namespace fs = std::filesystem;

