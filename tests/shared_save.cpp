// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\shared_save.cpp /link /OPT:REF
// shared_save.exe
// Run the real command and Late handlers against a synthetic world. No file IO.
#define NOMINMAX
#include "host.h"
static struct TestImage {
    BYTE* operator+(size_t offset) const;
} image;
#define g_exeBase image
#define GetModuleFileNameA(...) 0
#include "../lockstep/shared_save.cpp"
#undef GetModuleFileNameA
#undef g_exeBase

alignas(8) static BYTE world[COUNT_OFFSET + 4];
static int failures, saves, submissions, slot;
static bool fault;
static SaveMsg captured, written;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)

static void Save(BYTE* w)
{
    ++saves;
    memcpy(written.name, w + NAME_OFFSET, NAME_BYTES);
    written.zip = w[ZIP_OFFSET];
    CHECK(!w[REQUEST_OFFSET] && !*(int*)(w + COUNT_OFFSET));
    CHECK(!*(int*)(w + LEAVE_OFFSET));
    if (fault) RaiseException(0xE0000001, 0, 0, nullptr);
}

BYTE* TestImage::operator+(size_t offset) const
{
    if (offset == SAVE_RVA) return (BYTE*)Save;
    if (offset == WORLD_RVA || offset == CONFIG_RVA) return world;
    abort();
}

void Logf(const char*, ...) {}
bool SaveSync_IsHostRole() { return false; }
bool Determinism_SessionRunning() { return true; }
unsigned long long Determinism_StepCount() { return 12; }
void Commands_Submit(int kind, const void* data, size_t length)
{
    if (kind != LS_CMD_SAVE || length != sizeof(captured)) abort();
    ++submissions;
    memcpy(&captured, data, sizeof(captured));
}

static void Pending(bool leaving)
{
    memset(world, 0, sizeof(world));
    strcpy_s((char*)world + NAME_OFFSET, NAME_BYTES, "save/local");
    world[REQUEST_OFFSET] = world[ZIP_OFFSET] = 1;
    *(int*)(world + COUNT_OFFSET) = 4;
    *(int*)(world + LEAVE_OFFSET) = leaving;
    saves = submissions = slot = 0;
}

static void CheckLocal(bool leaving)
{
    CHECK(!strcmp((char*)world + NAME_OFFSET, "save/local"));
    CHECK(world[REQUEST_OFFSET] == 1 && world[ZIP_OFFSET] == 1);
    CHECK(*(int*)(world + COUNT_OFFSET) == 4);
    CHECK(*(int*)(world + LEAVE_OFFSET) == (int)leaving);
}

int main()
{
    g_configInt = [](void*, const char*) { return 0; };
    g_configIntPtr = [](void*, const char*) { return &slot; };
    SaveMsg remote = {"save/remote"};
    SaveMsg automatic = {};
    automatic.autosave = 1;
    for (int i = 0; i < 8; ++i) {
        bool leaving = (i & 1) != 0, automaticSave = (i & 2) != 0;
        fault = (i & 4) != 0;
        Pending(leaving);
        SaveMsg& incoming = automaticSave ? automatic : remote;
        CHECK(SharedSave_ApplyCommand(&incoming, sizeof(incoming)) == !fault);
        CHECK(saves == 1 && !strcmp(written.name, automaticSave ? "save/autosave1" : "save/remote"));
        CHECK(!written.zip && slot == (int)(automaticSave && !fault));
        CheckLocal(leaving);
        SharedSave_BeforeLate(world);
        if (leaving) {
            CHECK(!submissions);
            CheckLocal(true);
        } else {
            CHECK(submissions == 1 && captured.zip && !strcmp(captured.name, "save/local"));
            SharedSave_BeforeLate(world);
            CHECK(submissions == 1 && !world[REQUEST_OFFSET]);
        }
    }

    // With no competing request the manual save still becomes the current save.
    fault = false;
    memset(world, 0, sizeof(world));
    remote.zip = 1;
    CHECK(SharedSave_ApplyCommand(&remote, sizeof(remote)));
    CHECK(!strcmp((char*)world + NAME_OFFSET, remote.name) && written.zip && world[PACKED_OFFSET]);
    CHECK(!world[REQUEST_OFFSET] && !world[ZIP_OFFSET]);
    CHECK(SharedSave_ApplyCommand(&automatic, sizeof(automatic)));
    CHECK(!strcmp((char*)world + NAME_OFFSET, remote.name) && slot == 1);

    // Neither failed operation should replace the last successful save name.
    fault = true;
    SaveMsg next = {"save/next"};
    CHECK(!SharedSave_ApplyCommand(&next, sizeof(next)));
    CHECK(!strcmp((char*)world + NAME_OFFSET, remote.name) && world[PACKED_OFFSET]);
    CHECK(!SharedSave_ApplyCommand(&automatic, sizeof(automatic)));
    CHECK(!strcmp((char*)world + NAME_OFFSET, remote.name) && slot == 1);
    CHECK(!world[REQUEST_OFFSET] && !world[ZIP_OFFSET]);

    if (!failures) puts("Shared save checks passed.");
    return failures != 0;
}
