// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\world_options.cpp lockstep\world_refs.cpp
// world_options.exe
// Exercise the real UI hooks and command replay against a small synthetic world.
#define NOMINMAX
#include "../lockstep/building_switches.cpp"

static int failures, sent;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static bool capturing = true, loading;
static unsigned loads = 1;
static U64 epoch;
static SwitchMsg message;
alignas(8) static BYTE image[0xA55000];

void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool BuildingSettings_OwnsBuildingWord(const BYTE*, unsigned) { return false; }
bool BuildingSettings_OwnsSlotWord(const BYTE*, unsigned, unsigned, unsigned) { return false; }
bool Commands_Capturing() { return capturing; }
bool Commands_TakeUi() { return capturing; }
bool Commands_BuildingInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return epoch; }
unsigned Determinism_WorldLoads() { return loads; }
bool Determinism_WorldLoading() { return loading; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    CHECK(kind == LS_CMD_BUILDING_SWITCH && size == sizeof(message));
    if (size == sizeof(message)) memcpy(&message, data, size);
    ++sent;
}

static void Begin(bool click = false)
{
    image[DOWN_RVA] = click;
    sent = 0;
    BuildingSwitches_Before(false);
}

static void End() { BuildingSwitches_After(false); }

static void Disconnect()
{
    capturing = false;
    Begin();
    End();
    capturing = true;
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    BuildingSwitches_Bind(&host);
    auto& citizens = *(unsigned*)(World() + 0xB08);
    auto& other = *(unsigned*)(World() + 0xC798);

    // The first click after loading must wait for the ordered command.
    Begin(true);
    citizens = other = 1;
    End();
    CHECK(sent == 1 && citizens == 0 && other == 0);
    if (sent == 1) {
        CHECK(message.kind == KIND_WORLD && message.count == 2);
        CHECK(message.words[0].old == 0 && message.words[0].now == 1);
        CHECK(BuildingSwitches_ApplyCommand(&message, sizeof(message)));
        CHECK(citizens == 1 && other == 1);
    }

    // The menu on this PC may keep writing its old copy, even during an unrelated click.
    Begin();
    citizens = 0;
    End();
    CHECK(sent == 0 && citizens == 1);
    Begin(true);
    citizens = 0;
    End();
    CHECK(sent == 0 && citizens == 1);

    Begin(true); // Still holding the button while the menu repeats its stale value.
    citizens = 0;
    End();
    CHECK(sent == 0 && citizens == 1);
    Begin();
    End();
    Begin(true); // A new edit after a clean frame must get through.
    citizens = 0;
    End();
    CHECK(sent == 1 && citizens == 1);
    if (sent == 1) CHECK(BuildingSwitches_ApplyCommand(&message, sizeof(message)));
    CHECK(citizens == 0 && other == 1);

    // A load can finish without any disconnected UI frame.
    ++loads;
    citizens = other = 0;
    Begin();
    End();
    CHECK(sent == 0 && citizens == 0 && other == 0);

    // No menu edits are shared from the previous map while the load is pending.
    Disconnect();
    citizens = other = 0;
    Begin();
    End();
    loading = true;
    Begin(true);
    citizens = other = 1;
    End();
    CHECK(sent == 0);
    ++loads;
    loading = false;
    citizens = 1;
    other = 0;
    Begin();
    other = 1; // A stale menu write already on the first frame.
    End();
    CHECK(sent == 0 && citizens == 1 && other == 0);

    // Never restore a snapshot into a different world, even across one UI call.
    Disconnect();
    citizens = 1;
    other = 0;
    Begin();
    End();
    Begin(true);
    ++loads;
    citizens = other = 0;
    End();
    CHECK(sent == 0 && citizens == 0 && other == 0);
    Begin();
    End();
    CHECK(citizens == 0 && other == 0);

    // Send once while waiting. A new session must accept that same edit again.
    Disconnect();
    citizens = other = 0;
    Begin();
    End();
    Begin(true);
    other = 1;
    End();
    CHECK(sent == 1 && other == 0);
    Begin(true);
    other = 1;
    End();
    CHECK(sent == 0 && other == 0);
    Disconnect();
    Begin(true);
    other = 1;
    End();
    CHECK(sent == 1 && other == 0);
    if (sent == 1) {
        Begin(true);
        ++epoch;
        CHECK(BuildingSwitches_ApplyCommand(&message, sizeof(message)));
        End();
        CHECK(sent == 0 && other == 1);
    }
    printf("world options: %d failure(s)\n", failures);
    return failures != 0;
}
