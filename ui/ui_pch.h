#pragma once
// ============================================================
// ui.cpp -- Optimizer window, "Ring" design (Dear ImGui + DirectX 11)
//
// Everything the user sees lives here. Engine state comes in
// through bridge:: (see ui.h); nothing in this file touches the
// optimizer's internals directly.
//
// Rendering cost: the tray thread only calls ui_frame() while the
// window is visible, and ui_wait() paces it (the monitor's refresh
// rate while something is moving, 30 fps for seasonal ambient motion,
// ~10 fps focused-idle, ~2.5 fps in the background, zero when hidden
// in the tray).
//
// Motion: Ease / Spring / Progress (see ANIMATION) all run off one
// clamped, speed-scaled delta. Whole pages and popups fade in by
// post-transforming their vertices (FadeIn / PopIn), so individual
// draw calls don't need to know about it.
// ============================================================
// ui_pch.h: precompiled header for the window's files (ui/*.cpp): Windows, DirectX, Dear ImGui,
// the standard library and json.hpp are compiled once. Every ui/*.cpp includes it first.

#include "ui.h"

#include <windowsx.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <commdlg.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <array>
#include <functional>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_impl_win32.h"
#include "imgui/imgui_impl_dx11.h"
#include "../resources/resource.h"

#pragma warning(push, 0)
#include "json.hpp"
#pragma warning(pop)

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comdlg32.lib")

using json = nlohmann::json;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
