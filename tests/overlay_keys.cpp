// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the repository root:
// cl /nologo /std:c++20 /EHsc /MP2 /Gy /Icore /Ithird_party\imgui tests\overlay_keys.cpp third_party\imgui\imgui.cpp third_party\imgui\imgui_draw.cpp third_party\imgui\imgui_tables.cpp third_party\imgui\imgui_widgets.cpp third_party\imgui\misc\cpp\imgui_stdlib.cpp user32.lib /link /OPT:REF
// overlay_keys.exe
// Use the real bind functions with an in-memory profile. No game or window.
#define NOMINMAX
#include "../ui/chat.cpp"
#include "../lockstep/presence.cpp"

void Logf(const char*, ...) {}
ImTextureID GameAssets_Texture(const char*, ImVec2*) { return 0; }
ImVec2 GameText_Size(GameFont, float, const char*) { return {}; }
void GameText_Draw(ImDrawList*, GameFont, float, ImVec2, ImU32, const char*) {}
const char* T(const char* text) { return text; }
bool SyncBlock_IsActive() { return false; }
bool MultiplayerPage_IsOpen() { return false; }
float MainMenuHook_UiScale() { return 1; }
const char* Profile_GetNick() { return "Player"; }
bool LockstepNet_SessionStarted() { return false; }
bool LockstepNet_IsConnected() { return false; }
bool LockstepNet_IsHost() { return false; }
void LockstepNet_SendMark(int, const float*) {}
void LockstepNet_SendChat(const char*) {}
bool World_MousePoint(float*) { return false; }
int Camera_Project(const float*, float, float, float*, float*) { return 0; }
float ImGuiHook_UiScale() { return 1; }

static int failures, savedPing, savedChat, writes;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)

int Profile_GetInt(const char* section, const char* key, int def)
{
    if (!strcmp(section, "overlay")) {
        if (!strcmp(key, "ping_key") && savedPing) return savedPing;
        if (!strcmp(key, "chat_key") && savedChat) return savedChat;
    }
    return def;
}

void Profile_SetInt(const char* section, const char* key, int value)
{
    ++writes;
    CHECK(!strcmp(section, "overlay"));
    if (!strcmp(key, "ping_key")) savedPing = value;
    else if (!strcmp(key, "chat_key")) savedChat = value;
    else CHECK(false);
}

static void Shutdown()
{
    DeleteCriticalSection(&g_chatLock);
    DeleteCriticalSection(&g_marksLock);
    g_ready = g_marksReady = false;
    g_pingKey = DEFAULT_PING_KEY;
}

static void Startup(int ping, int chat, int expectedPing, int expectedChat)
{
    if (g_ready) Shutdown();
    writes = 0;
    savedPing = ping;
    savedChat = chat;
    ModHost host{};
    // core/main.cpp binds chat first. Presence is bound later by Commands_Bind.
    Chat_Bind(&host);
    DeleteCriticalSection(&g_lock); // the included modules share host.h in this test
    Presence_Bind(&host);
    DeleteCriticalSection(&g_lock);
    CHECK(Presence_GetPingKey() == expectedPing);
    CHECK(Chat_GetKey() == expectedChat);
    CHECK(Chat_GetKey() != Presence_GetPingKey());
    CHECK(!writes && savedPing == ping && savedChat == chat);
    CHECK(!Chat_SetKey(expectedPing));
    CHECK(!Presence_SetPingKey(expectedChat));
    CHECK(!writes && savedPing == ping && savedChat == chat);
    CHECK(Presence_GetPingKey() == expectedPing && Chat_GetKey() == expectedChat);
}

static void Modifiers(int both, int left, int right)
{
    Startup(both, left, both, VK_RETURN);
    CHECK(!Chat_SetKey(left) && !Chat_SetKey(right));
    CHECK(!writes && Chat_GetKey() == VK_RETURN);
    Startup(right, both, right, VK_RETURN);
    Startup(left, right, left, right);
    CHECK(!Chat_SetKey(both) && !Presence_SetPingKey(both));
    CHECK(!writes && Presence_GetPingKey() == left && Chat_GetKey() == right);
    CHECK(Presence_SetPingKey('P') && Chat_SetKey(both));
    CHECK(!Presence_SetPingKey(left) && !Presence_SetPingKey(right));
    CHECK(writes == 2 && savedPing == 'P' && savedChat == both);
    CHECK(Chat_SetKey(left) && Presence_SetPingKey(right));
    CHECK(savedPing == right && savedChat == left);
    CHECK(Presence_GetPingKey() == right && Chat_GetKey() == left);
}

int main()
{
    Startup(VK_RETURN, VK_OEM_3, VK_RETURN, VK_OEM_3); // swap the defaults
    Startup('P', VK_OEM_3, 'P', VK_OEM_3);
    Startup(VK_RETURN, VK_RETURN, VK_RETURN, VK_OEM_3); // conflicting profile
    Startup(VK_RETURN, 0, VK_RETURN, VK_OEM_3);
    Startup('P', 'P', 'P', VK_RETURN);
    Startup(0, 0, VK_OEM_3, VK_RETURN);
    Startup('P', 'C', 'P', 'C');
    Startup(VK_INSERT, VK_ESCAPE, VK_OEM_3, VK_RETURN);
    Startup(VK_MBUTTON, VK_XBUTTON2, VK_MBUTTON, VK_XBUTTON2);
    Modifiers(VK_SHIFT, VK_LSHIFT, VK_RSHIFT);
    Modifiers(VK_CONTROL, VK_LCONTROL, VK_RCONTROL);
    Modifiers(VK_MENU, VK_LMENU, VK_RMENU);
    Shutdown();
    if (!failures) puts("Overlay key bindings passed");
    return failures != 0;
}
