// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <wchar.h>
#include <atomic>

// A UI Automation object can outlive the client's visit to the window.
// At CoUninitialize the global interface table can still need its Release
// method (UIAutomationCore!ComInvokerMarshalingTarget). Keep one reference
// through the game's COM teardown. Never load the DLL, initialize COM, or
// change the accessibility response. Windows reclaims this reference at exit.
static void RetainLoadedUIAutomation()
{
    static std::atomic<HMODULE> retained{};
    if (retained.load()) return;
    DWORD error = GetLastError();
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n && n + ARRAYSIZE(L"\\UIAutomationCore.dll") <= MAX_PATH) {
        wcscat_s(path, L"\\UIAutomationCore.dll");
        HMODULE loaded = nullptr;
        if (GetModuleHandleExW(0, path, &loaded)) {
            HMODULE empty = nullptr;
            if (!retained.compare_exchange_strong(empty, loaded)) FreeLibrary(loaded); // extra reference only
        }
    }
    SetLastError(error);
}

static LRESULT ForwardGetObject(WNDPROC original, HWND hwnd, WPARAM wParam, LPARAM lParam)
{
    // UIA may already be present, or appear during the game's reply.
    RetainLoadedUIAutomation();
    LRESULT reply = CallWindowProc(original, hwnd, WM_GETOBJECT, wParam, lParam);
    RetainLoadedUIAutomation();
    return reply;
}
