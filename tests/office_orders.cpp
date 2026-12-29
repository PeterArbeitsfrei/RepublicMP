// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt:
// cl /nologo /EHsc /std:c++20 /Icore tests\office_orders.cpp && office_orders.exe
// Use the real capture and replay with a mock building and callbacks. No game needed.
#undef NDEBUG
#include <assert.h>
#include "../lockstep/popups.cpp"

static U64 building[0x1000 / 8];
static bool active = true, present = true, allowed = true;
static PopupMsg sent;
static size_t length;
static unsigned destroyed, allocated, made;
static bool noMemory;
static unsigned char input[(MAX_OFFICE_VALUES + 1) * VALUE_BYTES];
static unsigned char output[MAX_OFFICE_VALUES * VALUE_BYTES];

void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool Commands_TakeUi() { return active; }
bool Commands_BuildingInArea(U64 b) { return allowed && b == (U64)building; }
bool Ref_Building(U64 b, RouteRef& r)
{
    r = { 0, 8, 72 };
    return present && b == (U64)building;
}
U64 Ref_BuildingAt(const RouteRef& r)
{
    return present && r.place == 8 && r.check == 72 ? (U64)building : 0;
}
void Commands_Submit(int kind, const void* data, size_t size)
{
    assert(kind == LS_CMD_POPUP && !length && size <= sizeof(sent));
    length = size;
    memcpy(&sent, data, size);
}

static void Destroy(void*) { destroyed++; }
static U64 Allocate(size_t bytes)
{
    allocated++;
    assert(bytes == sent.count * VALUE_BYTES && bytes <= sizeof(output));
    memset(output, 0xcc, bytes);
    return noMemory ? 0 : (U64)output;
}
static void Check(unsigned index, U64 values, U64 argument)
{
    made++;
    assert(sent.index == index && argument == (U64)building + sent.list);
    U64* vec = (U64*)values;
    assert(vec[0] == (sent.count ? (U64)output : 0));
    assert(vec[1] == vec[2] && vec[1] - vec[0] == sent.count * VALUE_BYTES);
    assert(!memcmp(input, output, sent.count * VALUE_BYTES));
}
static void Order(U64 v, U64 b) { Check(4, v, b); }
static void Link(U64 v, U64 b) { Check(3, v, b); }
static void Next(U64 v, U64 b) { Check(0, v, b); }
static void Percent(U64 v, U64 list) { Check(6, v, list); }

static void Capture(CallbackFn callback, unsigned count, unsigned list = 0)
{
    length = destroyed = allocated = made = 0;
    U64 end = (U64)input + count * VALUE_BYTES;
    U64 vec[3] = { (U64)input, end, end };
    assert(!Decide(vec, (BYTE*)building + list, (U64)callback));
    assert(destroyed == 1);
    assert(!allocated && !made);
}
static void Refuse(const PopupMsg& m, size_t n)
{
    assert(!Popups_ApplyCommand(&m, n));
    assert(!allocated && !made);
}

int main()
{
    for (unsigned i = 0; i <= MAX_OFFICE_VALUES; i++) {
        float position = (float)(MAX_OFFICE_VALUES - i);
        memcpy(input + i * VALUE_BYTES + VALUE_FLOAT, &position, sizeof(position));
    }
    g_destroy = Destroy;
    g_new = Allocate;
    g_callbacks[0] = Next;
    g_callbacks[3] = Link;
    g_callbacks[4] = Order;
    g_callbacks[6] = Percent;

    const unsigned counts[] = { 0, 1, 64, 65, MAX_OFFICE_VALUES };
    for (unsigned n : counts) {
        Capture(Order, n);
        assert(sent.count == n && sent.list == 0 && length == (n <= 64 ? 284 : 28 + 4 * n));
        for (unsigned i = n; i < 64; i++) assert(!sent.values[i]);
        assert(Popups_ApplyCommand(&sent, length));
        assert(made == 1 && allocated == (n ? 1u : 0u));
    }
    Capture(Order, MAX_OFFICE_VALUES + 1);
    assert(!length);
    Capture(Link, 65);
    assert(!length);
    Capture(Link, 64);
    assert(length == 284 && Popups_ApplyCommand(&sent, length) && made == 1);
    Capture(Next, 1);
    assert(length == 284 && !sent.count && Popups_ApplyCommand(&sent, length) && made == 1);
    U64* list = building + kLists[0] / 8;
    list[0] = (U64)input;
    list[1] = list[0] + LIST_ELEMENT;
    Capture(Percent, 2, kLists[0]);
    Refuse(sent, length);
    list[1] += LIST_ELEMENT;
    assert(length == 284 && Popups_ApplyCommand(&sent, length) && made == 1);

    Capture(Order, 65);
    assert(!Popups_ApplyCommand(nullptr, length));
    Refuse(sent, 284);
    Refuse(sent, length - 1);
    Refuse(sent, length + 1);
    Refuse(sent, sizeof(sent) + 1);
    PopupMsg bad = sent;
    bad.index = 3;
    Refuse(bad, length);
    bad.index = CALLBACK_COUNT;
    Refuse(bad, length);
    bad = sent;
    bad.count = UINT_MAX;
    Refuse(bad, length);
    bad = sent;
    bad.list = kLists[0];
    Refuse(bad, length);
    bad = sent;
    bad.building.list = 1;
    Refuse(bad, length);
    bad = sent;
    bad.building.check++;
    Refuse(bad, length);
    present = false;
    Refuse(sent, length);
    present = true;
    allowed = false;
    Refuse(sent, length);
    allowed = true;
    g_callbacks[4] = nullptr;
    Refuse(sent, length);
    g_callbacks[4] = Order;
    g_new = nullptr;
    Refuse(sent, length);
    g_new = Allocate;
    noMemory = true;
    assert(!Popups_ApplyCommand(&sent, length) && allocated == 1 && !made);
    noMemory = false;

    Capture(Order, 65);
    assert(length == 288);
    bad = sent;
    const unsigned invalid[] = { 0x7fc00000, 0x7f800000, 0xff800000, 0x4e6e6b28 }; // NaN, infinities, 1e9
    for (unsigned bits : invalid) {
        memcpy(input + 64 * VALUE_BYTES + VALUE_FLOAT, &bits, sizeof(bits));
        Capture(Order, 65);
        assert(!length);
        bad.values[64] = bits;
        Refuse(bad, 288);
    }
    active = false;
    assert(Decide(nullptr, building, (U64)Order));
    assert(!length && destroyed == 1);
    puts("Office orders: capture and replay passed.");
}
