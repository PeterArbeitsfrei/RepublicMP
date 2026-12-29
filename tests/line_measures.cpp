// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\line_measures.cpp lockstep\world_refs.cpp /link /OPT:REF
// line_measures.exe
// Run the real Accept capture and restore around the line window's vehicle loop.
#define NOMINMAX
#include "../lockstep/line_accept.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
alignas(8) static BYTE image[WORLD_RVA + 0x13000], line[LINE_BYTES], copyLine[LINE_BYTES];
static U64 manager[6], lines[] = { (U64)line };
static unsigned sent;

struct Vehicle {
    BYTE other[0x66C];
    unsigned measure;
};
static Vehicle fleet[MAX_ELEMENTS + 1];
static U64 vehicles[MAX_ELEMENTS + 1];

void Logf(const char*, ...) {}
bool ReadablePtr(const void* p, size_t) { return p != nullptr; }
bool Commands_LineInArea(U64) { return true; }
bool Commands_StationInArea(U64) { return true; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    CHECK(kind == LS_CMD_LINE_ACCEPT && data && size);
    StandIn decoded;
    U64 target = 0;
    CHECK(!Decode((const BYTE*)data, size, decoded, target) && target == (U64)line);
    ++sent;
}

static void Click(unsigned count, bool expected)
{
    for (unsigned i = 0; i < count; ++i) {
        vehicles[i] = (U64)&fleet[i];
        fleet[i].measure = 0x41000000u + i;
    }
    SetVec(line + LINE_VEHICLES, vehicles, count * sizeof(U64));
    sent = 0;
    CHECK(LineAccept_Capture((U64)line, (U64)copyLine));
    CHECK(sent == (expected ? 1u : 0u));

    // The window still resets these fields between its two intercepted
    // calls, even when a removed station prevented a command being sent.
    for (unsigned i = 0; i < count; ++i) fleet[i].measure = 0xBF800000u;
    LineAccept_RestoreMeasures();
    unsigned changed = 0;
    for (unsigned i = 0; i < count; ++i)
        if (fleet[i].measure != 0x41000000u + i) ++changed;
    if (changed) printf("%u of %u vehicles changed locally (sent %u)\n", changed, count, sent);
    CHECK(!changed);
    fleet[0].measure = 123;
    LineAccept_RestoreMeasures();
    CHECK(fleet[0].measure == 123);
}

int main()
{
    ModHost host = {};
    host.exeBase = image;
    WorldRefs_Bind(&host);
    LineAccept_Bind(&host);
    *(U64*)(World() + LINES_OFFSET) = (U64)manager;
    SetVec((BYTE*)manager, lines, sizeof(lines));

    unsigned station = 37;
    U64 stations[] = { (U64)&station };
    SetVec(copyLine + LINE_STATIONS, stations, sizeof(stations));
    SetVec(World() + 0x11B08, stations, sizeof(stations));
    g_ready = 1;
    Click(2, true);
    SetVec(World() + 0x11B08, nullptr, 0); // Another player demolished the stop.
    Click(2, false);
    SetVec(World() + 0x11B08, stations, sizeof(stations));
    g_ready = 0;
    Click(3, false);
    g_ready = 1;
    Click(0, true);
    Click(MAX_ELEMENTS, true);
    Click(MAX_ELEMENTS + 1, true);
    // These three arrays share the decoder's stop limit, unlike the local fleet.
    static U64 rows[MAX_STOPS + 1];
    for (unsigned field : { LINE_STATIONS, LINE_MEASURES, LINE_COUNTS }) {
        unsigned width = field == LINE_STATIONS ? 8 : 4;
        SetVec(copyLine + field, rows, MAX_STOPS * width);
        Click(2, true);
        SetVec(copyLine + field, rows, (MAX_STOPS + 1) * width);
        Click(2, false);
        SetVec(copyLine + field, nullptr, 0);
    }
    Click(1, true);
    if (failures) return 1;
    puts("Line vehicle measures passed.");
}
