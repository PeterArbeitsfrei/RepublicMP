// SPDX-License-Identifier: GPL-3.0-only
// Run from an x64 Native Tools prompt in the repository root.
// cl /nologo /std:c++20 /EHsc tests\uia_lifetime.cpp /link user32.lib ole32.lib
// uia_lifetime.exe
// Use a real system module in this test process. Never call an object
// after unloading its implementation.
#include <windows.h>
#include <stdio.h>
#include "../game/uia_lifetime.h"

static int failures, forwards;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static HMODULE borrower;
static const wchar_t* const library = L"UIAutomationCore.dll";
static constexpr LPARAM root = -25; // UiaRootObjectId

static LRESULT CALLBACK GameWindow(HWND window, UINT message, WPARAM w, LPARAM l)
{
    CHECK(!window && message == WM_GETOBJECT && w == 42 && l == root);
    if (++forwards == 2) borrower = LoadLibraryExW(library, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetLastError(123);
    return 793;
}

int main()
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) return 2;
    HMODULE initial = GetModuleHandleW(library);
    RetainLoadedUIAutomation(); // before window subclassing
    CHECK(GetModuleHandleW(library) == initial);
    CHECK(ForwardGetObject(GameWindow, nullptr, 42, root) == 793);
    CHECK(GetModuleHandleW(library) == initial); // a request alone must not load UIA

    // The window's reply acquired a library reference during dispatch.
    CHECK(ForwardGetObject(GameWindow, nullptr, 42, root) == 793);
    CHECK(GetLastError() == 123);
    if (!borrower) return 2;
    CHECK(FreeLibrary(borrower));
    CHECK(GetModuleHandleW(library) == borrower);
    CHECK(ForwardGetObject(GameWindow, nullptr, 42, root) == 793);
    CHECK(forwards == 3);
    CHECK(GetModuleHandleW(library) == borrower);
    CoUninitialize();
    CHECK(GetModuleHandleW(library) == borrower);
    return failures != 0;
}
