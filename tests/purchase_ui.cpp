// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\purchase_ui.cpp
// purchase_ui.exe
#define NOMINMAX
#include "../lockstep/purchase.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static bool capturing, step, applying, replayThread;
static CONTEXT caller;
alignas(8) static BYTE image[0xA00000], window[WINDOW_BYTES], type[TYPE_STRIDE], depot[8];
static BYTE* buildings[] = {depot};

void Logf(const char*, ...) {}
bool Commands_TakeLocal() { return capturing && !step && !applying; }
bool Commands_TakeUi() { return capturing && !(applying && replayThread); }
bool Commands_BuildingInArea(unsigned long long) { return true; }

// Stop the synthetic click at submission, before it calls the game's sound routine.
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_PURCHASE || size != sizeof(PurchaseMsg)) abort();
    throw *static_cast<const PurchaseMsg*>(data);
}

static void Buy(unsigned kind)
{
    *(unsigned*)(window + 0x23C) = kind;
    bool submitted = false;
    try {
        CHECK(!Purchase_OnPress(true, &caller));
    } catch (const PurchaseMsg& m) {
        submitted = true;
        CHECK(m.kind == kind && m.depot.place == 0 && m.depot.id == 73);
        CHECK(m.typeIndex == 0 && m.typeCheck == TypeCheck(type));
        CHECK(m.rubles == 123 && m.dollars == 45 && m.variant == 2);
    }
    CHECK(submitted);
}

int main()
{
    ModHost host = {nullptr, image, sizeof(image), nullptr};
    Purchase_Bind(&host);
    g_routinesOk = 1;
    BYTE* world = image + WORLD_RVA;
    *(BYTE***)(world + BUILDINGS_OFFSET) = buildings;
    *(BYTE***)(world + BUILDINGS_OFFSET + 8) = buildings + 1;
    *(BYTE**)(world + TYPES_OFFSET) = type;
    *(BYTE**)(world + TYPES_OFFSET + 8) = type + sizeof(type);
    *(int*)depot = 73;
    *(int*)(type + 0x664C) = 2;
    window[0x20] = 1;
    *(unsigned*)(window + 0x23C) = 1;
    *(BYTE**)(window + 0x240) = depot;
    caller.Rip = (DWORD64)(image + PRESS_RETURN_RVA);
    caller.R12 = (DWORD64)world;
    caller.R13 = (DWORD64)type;
    caller.R14 = (DWORD64)window;
    double rubles = 123, dollars = 45;
    memcpy(&caller.Xmm12, &rubles, 8);
    memcpy(&caller.Xmm13, &dollars, 8);

    CHECK(Purchase_OnPress(true, &caller)); // single player
    capturing = true;
    Buy(1);
    step = true;
    Buy(1);
    Buy(5);
    step = false;
    applying = true; // a different thread is replaying a command
    Buy(2);
    Buy(7);
    replayThread = true;
    CHECK(Purchase_OnPress(true, &caller));
    replayThread = false;
    CHECK(!Purchase_OnPress(false, &caller));
    *(unsigned*)(window + 0x23C) = 0xB; // choosing a replacement, not buying
    CHECK(Purchase_OnPress(true, &caller));
    *(unsigned*)(window + 0x23C) = 1;
    *(BYTE**)(window + 0x240) = nullptr; // a refused purchase must not run locally
    CHECK(!Purchase_OnPress(true, &caller));
    if (!failures) puts("Purchase UI checks passed.");
    return failures != 0;
}
