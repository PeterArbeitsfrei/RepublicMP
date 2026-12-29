// SPDX-License-Identifier: GPL-3.0-only
#include "imgui_hook.h"
#include "window_focus.h"
#include "uia_lifetime.h"
#include "main_menu_hook.h"
#include "input_block.h"
#include "../ui/main_menu.h"
#include "../ui/debug_window.h"
#include "../ui/sync_block.h"
#include "../ui/multiplayer_page.h"
#include "../ui/chat.h"
#include "../lockstep/presence.h"
#include "../modes/mode.h"
#include "../core/guard.h"
#include "../ui/workshop_panel.h"
#include "../core/profile.h"

#include "imgui.h"
#include "imgui_internal.h" // ErrorRecoveryStoreState / TryToRecoverState
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include <d3d11.h>
#include <math.h>

// Declared in imgui_impl_win32.h only under IMGUI_IMPL_API; re-declared here.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static ID3D11Device* g_pd3dDevice = nullptr;
static ID3D11DeviceContext* g_pd3dContext = nullptr;
static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
static HWND g_hwnd = nullptr;
static WNDPROC g_originalWndProc = nullptr;
static bool g_initialized = false;
static bool g_insertWasDown = false;

bool g_imguiVisible = false; // a debug tool now: INSERT shows it; the MULTIPLAYER page is the players' UI

// ---------------------------------------------------------------------------
// Scale
// ---------------------------------------------------------------------------

// Everything was drawn in fixed pixels with the 13 px bitmap font: on a 4K
// screen the overlay and the other players' cursors were half as big as on a
// 1080p one (2026-11-09). The game's menu scale (exe+995214, the screen's
// height over 1440 at its 100%) brought to 1 at 1080 lines sets the overlay's,
// times the player's own size; ImGui 1.92 draws its fonts at any size.
#define BASE_FONT_PX 13.0f
#define OVERLAY_SIZE_MIN 75
#define OVERLAY_SIZE_MAX 200
static ImGuiStyle g_baseStyle;
static float g_scale = 1.0f, g_appliedScale = 0.0f;
static int g_sizePercent = 100;

float ImGuiHook_UiScale() { return g_scale; }
int ImGuiHook_GetSizePercent() { return g_sizePercent; }

void ImGuiHook_SetSizePercent(int percent)
{
    g_sizePercent = percent < OVERLAY_SIZE_MIN ? OVERLAY_SIZE_MIN : percent > OVERLAY_SIZE_MAX ? OVERLAY_SIZE_MAX : percent;
    Profile_SetInt("overlay", "ui_scale", g_sizePercent);
}

static void ApplyScale()
{
    float s = MainMenuHook_UiScale() * (1440.0f / 1080.0f);
    s = s < 0.75f ? 0.75f : s > 4.0f ? 4.0f : s;
    s *= g_sizePercent / 100.0f;
    g_scale = s;
    if (fabsf(s - g_appliedScale) < 0.005f) return;
    ImGuiStyle& style = ImGui::GetStyle();
    style = g_baseStyle;
    style.ScaleAllSizes(s);
    style.FontSizeBase = BASE_FONT_PX * s; // the default size; a size pushed by hand stays as given
    style.MouseCursorScale = s;
    g_appliedScale = s;
    Logf("republicmp  IMGUI: overlay scale %.2f (%d%% of the screen's)", s, g_sizePercent);
}

// The Proggy shapes as before, scalable now (ImGui's vector copy), and a
// system font merged in for what it lacks (Cyrillic and the rest of a chat):
// Segoe UI, else Tahoma (Wine has one), else Arial.
static void LoadFonts(ImGuiIO& io)
{
    io.Fonts->AddFontDefaultVector();
    wchar_t dir[MAX_PATH];
    UINT n = GetWindowsDirectoryW(dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 32) return;
    static const wchar_t* const kFonts[] = { L"segoeui.ttf", L"tahoma.ttf", L"arial.ttf" };
    for (const wchar_t* name : kFonts) {
        wchar_t path[MAX_PATH];
        swprintf_s(path, L"%ls\\Fonts\\%ls", dir, name);
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) continue;
        char utf8[MAX_PATH * 3];
        if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), nullptr, nullptr)) continue;
        ImFontConfig merge;
        merge.MergeMode = true;
        if (io.Fonts->AddFontFromFileTTF(utf8, BASE_FONT_PX, &merge)) {
            Logf("republicmp  IMGUI: font Proggy (vector) with %s for the other letters", utf8);
            return;
        }
    }
    Logf("republicmp  IMGUI: font Proggy (vector) only - no system font for other letters");
}

// ImGui keeps the windows' places in imgui.ini in the current folder unless told
// otherwise, which is the game's. An older one moves over once so the windows
// stay where they were; the move fails harmlessly when there is nothing to move
// or the new file already exists.
static void PlaceImGuiIni(ImGuiIO& io)
{
    static char s_path[(MAX_PATH + 32) * 3]; // ImGui keeps the pointer; UTF-8
    const wchar_t* dir = Host_GameDir();
    if (!dir[0]) return;

    wchar_t oldPath[MAX_PATH + 32], newPath[MAX_PATH + 32];
    swprintf_s(oldPath, L"%ls\\imgui.ini", dir);
    swprintf_s(newPath, L"%ls\\RepublicMP\\imgui.ini", dir);
    MoveFileW(oldPath, newPath);

    if (WideCharToMultiByte(CP_UTF8, 0, newPath, -1, s_path, sizeof(s_path), nullptr, nullptr))
        io.IniFilename = s_path;
}

void ImGuiHook_Bind(const ModHost* host)
{
    ModHost_Bind(host);
}

static void CreateRenderTarget(IDXGISwapChain* swapChain)
{
    ID3D11Texture2D* backBuffer = nullptr;
    swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&backBuffer);
    if (backBuffer)
    {
        g_pd3dDevice->CreateRenderTargetView(backBuffer, nullptr, &g_mainRenderTargetView);
        backBuffer->Release();
    }
}

static void CleanupRenderTarget()
{
    if (g_mainRenderTargetView)
    {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

static LRESULT CALLBACK HookedWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_GETOBJECT) return ForwardGetObject(g_originalWndProc, hwnd, wParam, lParam);

    // The sync-block screen must keep receiving input even while the overlay is
    // hidden with INSERT.
    bool syncBlocking = SyncBlock_IsActive();
    bool page = MultiplayerPage_IsOpen() || WorkshopPanel_IsOpen(); // the MULTIPLAYER page or the join's Workshop screen
    // ...and its button beside the game's Escape menu takes clicks too.
    bool menuButton = MultiplayerPage_MenuButtonShown();
    // ...and so does the chat, over the game, while it is on screen.
    bool chat = Chat_Shown();
    bool effectiveVisible = g_imguiVisible || syncBlocking || page || menuButton || chat;

    ImGuiIO& io = ImGui::GetIO();

    // Draw ImGui's own cursor only while the mouse is over an ImGui window, or
    // while the sync-block screen is up (it uses NoInputs and never captures the
    // mouse). Elsewhere the game's own cursor handling runs unmodified.
    bool showOurCursor = syncBlocking || ((g_imguiVisible || page || menuButton || chat) && io.WantCaptureMouse);
    io.MouseDrawCursor = showOurCursor;

    // Releases always reach ImGui: what it shows can vanish between a press and
    // its release (the game closes its menu), and a button it thinks still held
    // would eat the next press.
    bool release = msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP || msg == WM_KEYUP ||
                   msg == WM_SYSKEYUP;
    if (effectiveVisible || release)
        ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);

    bool imguiWantsInput = effectiveVisible && (io.WantCaptureMouse || io.WantCaptureKeyboard);

    // During a sync all input is swallowed regardless of ImGui's capture flags;
    // while our page covers the menu, every key is ours (Escape included).
    bool pageKey = page && (msg == WM_KEYDOWN || msg == WM_CHAR); // releases go through: no key left held
    if (imguiWantsInput || syncBlocking || pageKey)
    {
        // Consumed by ImGui, or dropped during a sync - do not forward to the game.
        switch (msg)
        {
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: case WM_MOUSEMOVE:
        case WM_KEYDOWN: case WM_CHAR: case WM_SYSKEYDOWN:
            return TRUE; // key releases go through: the game never keeps a key held

        }
    }

    // Swallow WM_SETCURSOR only while we draw the cursor, so the game cannot
    // override our sprite; otherwise let the game handle it.
    if (showOurCursor && msg == WM_SETCURSOR)
        return TRUE;

    return CallWindowProc(g_originalWndProc, hwnd, msg, wParam, lParam);
}

ID3D11Device* ImGuiHook_Device()
{
    return g_pd3dDevice;
}

void ImGuiHook_EnsureInit(IDXGISwapChain* swapChain)
{
    if (g_initialized || !swapChain)
        return;

    if (FAILED(swapChain->GetDevice(__uuidof(ID3D11Device), (void**)&g_pd3dDevice)) || !g_pd3dDevice)
        return;
    g_pd3dDevice->GetImmediateContext(&g_pd3dContext);

    DXGI_SWAP_CHAIN_DESC desc = {};
    swapChain->GetDesc(&desc);
    g_hwnd = desc.OutputWindow;
    if (!g_hwnd)
        return;

    CreateRenderTarget(swapChain);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    PlaceImGuiIni(io);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    g_baseStyle = ImGui::GetStyle();
    LoadFonts(io);
    ImGuiHook_SetSizePercent(Profile_GetInt("overlay", "ui_scale", 100));

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dContext);

    RetainLoadedUIAutomation(); // a client may have visited during startup
    // Subclass the game window now that its HWND is known.
    g_originalWndProc = (WNDPROC)SetWindowLongPtr(g_hwnd, GWLP_WNDPROC, (LONG_PTR)HookedWndProc);

    g_initialized = true;
    Logf("republicmp  IMGUI: initialized, hwnd=%p", (void*)g_hwnd);
}

void ImGuiHook_NewFrameAndRender()
{
    if (!g_initialized)
        return;

    // INSERT toggles the overlay (only while the game window has focus).
    bool insertDown = IsGameWindowFocused() && (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    if (insertDown && !g_insertWasDown)
        g_imguiVisible = !g_imguiVisible;
    g_insertWasDown = insertDown;
    // The MULTIPLAYER item of the game's main menu opens our page over it.
    if (MainMenuHook_TakeClick())
        MultiplayerPage_Open();
    MultiplayerPage_Tick();
    bool page = MultiplayerPage_IsOpen();
    bool workshop = WorkshopPanel_IsOpen(); // the join's Workshop screen: modal, as the page
    bool modal = page || workshop;

    // The sync-block screen renders even while the overlay is hidden.
    bool syncBlocking = SyncBlock_IsActive();

    // Refresh the cursor flag for frames where hover changed without a message.
    ImGuiIO& io = ImGui::GetIO();
    bool chat = Chat_Shown();
    io.MouseDrawCursor =
        syncBlocking || ((g_imguiVisible || modal || MultiplayerPage_MenuButtonShown() || chat) && io.WantCaptureMouse);
    // What goes to the mod's windows does not reach the game too (game/input_block).
    // The page is modal, like the game's own menus: while it is up the game gets
    // no click and no key. The Escape that closed it stays ours until released,
    // so it does not open the game's pause menu as well; so does the left
    // button that clicked BACK - the game took that held button as its own and,
    // at a high game speed, answered it on every tick of the frame.
    // The chat stops nothing: only a click on it and the keys of a line being
    // typed are its (the Escape that stops typing too, until released).
    static bool s_escapeHeld = false, s_mouseHeld = false;
    bool chatTyping = Chat_Typing();
    s_escapeHeld = (modal || chatTyping || s_escapeHeld) && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    s_mouseHeld = (modal || s_mouseHeld) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool menuButton = MultiplayerPage_MenuButtonShown(); // beside the game's Escape menu
    InputBlock_SetUiCapture(modal || s_mouseHeld || ((g_imguiVisible || menuButton || chat) && io.WantCaptureMouse),
                            modal || s_escapeHeld || chatTyping || (g_imguiVisible && io.WantTextInput));

    // The other players' cursors and pings show while the overlay is hidden too.
    bool presence = Presence_Active();
    bool modeOverlay = Modes_WantsOverlay();
    if (!g_imguiVisible && !syncBlocking && !presence && !modeOverlay && !modal && !menuButton)
        return;

    ApplyScale();
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // A window that throws (core/guard.h) leaves a Begin without its End: the
    // stacks are put back before Render, so the next frame starts clean.
    ImGuiErrorRecoveryState recovery;
    ImGui::ErrorRecoveryStoreState(&recovery);
    bool drawn = Guard_Call("the overlay's windows", [&] {
        if (page) MultiplayerPage_Draw(); // under the overlay's windows
        if (menuButton) MultiplayerPage_DrawMenuButton();
        if (g_imguiVisible) {
            g_mainMenu.Draw();
            g_debug_window.Draw();
        }
        if (presence) Presence_Frame(); // under the windows (background draw list)
        if (modeOverlay) Modes_DrawOverlay();
        if (presence) Chat_Frame(); // over the windows above; the chat key works while it is hidden too
        SyncBlock_Draw(); // drawn last (on top), independent of g_imguiVisible
        if (workshop) WorkshopPanel_Draw(); // the join's Workshop screen, over the join screen
    });
    if (!drawn) {
        bool assertOn = io.ConfigErrorRecoveryEnableAssert;
        io.ConfigErrorRecoveryEnableAssert = false;
        ImGui::ErrorRecoveryTryToRecoverState(&recovery);
        io.ConfigErrorRecoveryEnableAssert = assertOn;
    }

    ImGui::Render();
    g_pd3dContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    // ResizeBuffers is not hooked: a runtime resolution change would leave
    // g_mainRenderTargetView stale (fix: recreate the render target on resize).
}
