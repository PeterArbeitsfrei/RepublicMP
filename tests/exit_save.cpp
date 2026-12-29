// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\exit_save.cpp /link /OPT:REF
// exit_save.exe
// Run the real save wrapper under a disposable directory, without a game.
#define NOMINMAX
#include "host.h"
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;
static std::string executable;
static DWORD TestModule(HMODULE, char* out, DWORD bytes)
{
    return strcpy_s(out, bytes, executable.c_str()) == 0 ? (DWORD)executable.size() : 0;
}
#define GetModuleFileNameA TestModule
#include "../save/mod_save.cpp"
#undef GetModuleFileNameA

static int failures, calls, metadata;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
void Logf(const char*, ...) {}
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { abort(); }

static fs::path slot;
static bool expectExit;
static void GameSave(BYTE* world)
{
    ++calls;
    if (!expectExit) return;
    CHECK(!strcmp((char*)world + SAVE_NAME_OFFSET, "saved_last"));
    CHECK(fs::is_directory(slot));
    std::ofstream game(slot / "vehicles.bin");
    game << "world";
    CHECK(game.good());
}

static void Save(const char* name, bool exiting = false)
{
    BYTE world[SAVE_NAME_OFFSET + NAME_BYTES] = {};
    strcpy_s((char*)world + SAVE_NAME_OFFSET, NAME_BYTES, name);
    expectExit = exiting;
    calls = metadata = 0;
    HookedSave(world);
    CHECK(calls == 1 && metadata == (exiting ? 1 : 0));
}

int main()
{
    auto root = fs::temp_directory_path() / ("RepublicMP-exit-" + std::to_string(GetCurrentProcessId()) +
                                            "-" + std::to_string(GetTickCount64()));
    if (!fs::create_directory(root)) return 2;
    executable = (root / "test.exe").string();
    auto media = root / "media_soviet";
    slot = media / "saved_last";
    o_save = GameSave;
    ModSave_Add("check", [] {
        CHECK(calls == 1 && fs::is_regular_file(slot / "vehicles.bin"));
        ++metadata;
    }, nullptr);

    // Never create the parent or any user-chosen slot.
    Save("saved_last");
    CHECK(!fs::exists(media));
    fs::create_directory(media);
    fs::create_directory(media / "save");
    Save("save/saved_last");
    Save("saved_last_copy");
    Save("save/autosave1");
    CHECK(fs::is_empty(media / "save") && !fs::exists(media / "saved_last_copy") && !fs::exists(slot));

    // A file occupying the reserved name stays intact. The game still runs.
    std::ofstream(slot) << "keep";
    Save("saved_last");
    CHECK(fs::is_regular_file(slot) && fs::file_size(slot) == 4);
    fs::remove(slot);
    Save("saved_last", true);
    CHECK(fs::is_regular_file(slot / MOD_SAVE_FILE));
    if (fs::is_directory(slot)) {
        std::ofstream(slot / "keep.txt") << "existing";
        Save("saved_last", true);
        CHECK(fs::is_regular_file(slot / "keep.txt"));
        fs::remove(slot / "keep.txt");
        fs::remove(slot / MOD_SAVE_FILE);
        fs::remove(slot / "vehicles.bin");
        fs::remove(slot);
    }
    fs::remove(media / "save");
    fs::remove(media);
    fs::remove(root);
    printf("Exit save: %d failures\n", failures);
    return failures != 0;
}
