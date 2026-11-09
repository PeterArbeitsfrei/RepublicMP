// SPDX-License-Identifier: GPL-3.0-only
// Proxy DLL for integrating a multiplayer mod into a game's executable file, experimental version by E3418 (XINPUT9_1_0.DLL)
//
// The four XInput exports, each a function that calls the system's own
// xinput9_1_0.dll, loaded from the system folder on the first call. They were
// forwarders to \\.\GLOBALROOT\SystemRoot\System32\XINPUT9_1_0, a path Wine
// (Proton) may not resolve; GetSystemDirectory works on Windows and under Wine
// alike. Under Proton the game takes this file only with the override
// WINEDLLOVERRIDES="xinput9_1_0=n,b" (Wine prefers its built-in one).
#include <windows.h>

#pragma comment(linker, "/export:XInputGetCapabilities=Proxy_XInputGetCapabilities,@2")
#pragma comment(linker, "/export:XInputGetDSoundAudioDeviceGuids=Proxy_XInputGetDSoundAudioDeviceGuids,@3")
#pragma comment(linker, "/export:XInputGetState=Proxy_XInputGetState,@4")
#pragma comment(linker, "/export:XInputSetState=Proxy_XInputSetState,@5")

typedef DWORD(WINAPI* GetStateFn)(DWORD user, void* state);
typedef DWORD(WINAPI* SetStateFn)(DWORD user, void* vibration);
typedef DWORD(WINAPI* GetCapabilitiesFn)(DWORD user, DWORD flags, void* capabilities);
typedef DWORD(WINAPI* GetGuidsFn)(DWORD user, GUID* render, GUID* capture);

static GetStateFn s_getState;
static SetStateFn s_setState;
static GetCapabilitiesFn s_getCapabilities;
static GetGuidsFn s_getGuids;
static INIT_ONCE s_once = INIT_ONCE_STATIC_INIT;

// The system's xinput9_1_0.dll and its four functions; none when it cannot be
// loaded or the load gave this very file back (the calls then report no pad).
static BOOL CALLBACK LoadSystemXInput(PINIT_ONCE, PVOID, PVOID*) {
	wchar_t path[MAX_PATH];
	UINT n = GetSystemDirectoryW(path, MAX_PATH);
	if (n == 0 || n + 17 >= MAX_PATH) return TRUE;
	lstrcatW(path, L"\\xinput9_1_0.dll");
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		(LPCWSTR)&LoadSystemXInput, &self);
	HMODULE real = LoadLibraryW(path);
	if (!real || real == self) return TRUE;
	s_getState = (GetStateFn)GetProcAddress(real, "XInputGetState");
	s_setState = (SetStateFn)GetProcAddress(real, "XInputSetState");
	s_getCapabilities = (GetCapabilitiesFn)GetProcAddress(real, "XInputGetCapabilities");
	s_getGuids = (GetGuidsFn)GetProcAddress(real, "XInputGetDSoundAudioDeviceGuids");
	return TRUE;
}

static void Load() {
	InitOnceExecuteOnce(&s_once, LoadSystemXInput, nullptr, nullptr);
}

extern "C" DWORD WINAPI Proxy_XInputGetState(DWORD user, void* state) {
	Load();
	return s_getState ? s_getState(user, state) : ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputSetState(DWORD user, void* vibration) {
	Load();
	return s_setState ? s_setState(user, vibration) : ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputGetCapabilities(DWORD user, DWORD flags, void* capabilities) {
	Load();
	return s_getCapabilities ? s_getCapabilities(user, flags, capabilities) : ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputGetDSoundAudioDeviceGuids(DWORD user, GUID* render, GUID* capture) {
	Load();
	return s_getGuids ? s_getGuids(user, render, capture) : ERROR_DEVICE_NOT_CONNECTED;
}
