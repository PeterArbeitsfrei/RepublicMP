// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\line_definitions.cpp lockstep\world_refs.cpp /link /OPT:REF
// line_definitions.exe
// Exercise the line window's real codec with two differently ordered catalogues.
#define NOMINMAX
#include "../lockstep/line_accept.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
alignas(8) static BYTE image[WORLD_RVA + 0x13000], line[LINE_BYTES], copyLine[LINE_BYTES], record[RECORD_BYTES];
static U64 manager[6], lines[] = { (U64)line };

bool ReadablePtr(const void* p, size_t) { return p != nullptr; }
void Logf(const char*, ...) {}
bool Commands_LineInArea(U64) { return true; }
bool Commands_StationInArea(U64) { return true; }
void Commands_Submit(int, const void*, size_t) { abort(); }

struct Catalogue {
    alignas(8) BYTE types[2][TYPE_STRIDE], resource[RESOURCE_STRIDE];
    void Bind(const char* first, const char* second)
    {
        strcpy_s((char*)types[0] + 0x200, 64, first);
        strcpy_s((char*)types[1] + 0x200, 64, second);
        SetVec(World() + TYPES, types, sizeof(types));
        SetVec(World() + RESOURCES, resource, sizeof(resource));
    }
};
static Catalogue host, guest;

static bool Receive(const Writer& w, Catalogue& local, unsigned truck)
{
    StandIn dst;
    U64 target = 0;
    if (Decode(w.b.data(), w.b.size(), dst, target)) return false;
    CHECK(target == (U64)line && dst.records.size() == RECORD_BYTES);
    for (unsigned off : { 0u, HALF_BYTES + 0u }) {
        BYTE* half = dst.records.data() + off;
        U64* pair = *(U64**)(half + HALF_PAIRS);
        CHECK(pair[0] == (U64)local.types[truck] && pair[1] == 77);
        for (unsigned field : kHalfPtrs) {
            U64* row = *(U64**)(half + field);
            CHECK(row[0] == (U64)local.types[1 - truck] && row[1] == (U64)local.types[truck]);
            CHECK(row[2] == (U64)local.resource && row[3] == 0);
        }
    }
    return true;
}

int main()
{
    ModHost mod = {};
    mod.exeBase = image;
    WorldRefs_Bind(&mod);
    LineAccept_Bind(&mod);
    *(U64*)(World() + LINES_OFFSET) = (U64)manager;
    SetVec((BYTE*)manager, lines, sizeof(lines));
    SetVec(copyLine + LINE_RECORDS, record, sizeof(record));
    host.Bind("truck", "truck_new");
    U64 pair[] = { (U64)host.types[0], 77 };
    U64 row[] = { (U64)host.types[1], (U64)host.types[0], (U64)host.resource, 0 };
    for (unsigned off : { 0u, HALF_BYTES + 0u }) {
        SetVec(record + off + HALF_PAIRS, pair, sizeof(pair));
        for (unsigned field : kHalfPtrs) SetVec(record + off + field, row, sizeof(row));
    }
    Writer w;
    CHECK(!Encode((U64)line, (U64)copyLine, w));
    CHECK(Receive(w, host, 0));
    guest.Bind("truck_new", "truck");
    CHECK(Receive(w, guest, 1));
    guest.Bind("truck_new", "missing");
    CHECK(!Receive(w, guest, 1));
    guest.Bind("truck", "truck");
    CHECK(!Receive(w, guest, 1));
    host.Bind("truck", "truck");
    Writer duplicate;
    CHECK(Encode((U64)line, (U64)copyLine, duplicate));
    host.Bind("truck", "truck_new");
    memset(host.types[0] + 0x200, 'x', 64);
    Writer unbounded;
    CHECK(Encode((U64)line, (U64)copyLine, unbounded));
    char longName[64];
    memset(longName, 'x', 63);
    longName[63] = 0;
    host.Bind(longName, "truck");
    Writer bounded;
    CHECK(!Encode((U64)line, (U64)copyLine, bounded));
    guest.Bind("truck", longName);
    CHECK(Receive(bounded, guest, 1));

    // A legacy model index, forward reference, embedded NUL and truncated name.
    for (std::vector<BYTE> bytes : { std::vector<BYTE>{ 2, 0, 0, 0, 0 }, { 3, 1, 0, 0, 0 },
                                     { 3, 0, 0, 0, 0, 6, 't', 'r', 'u', 'c', 'k', 0 },
                                     { 3, 0, 0, 0, 0, 6, 't', 'r', 'u', 'c', 'k' } }) {
        Reader in = { bytes.data(), bytes.size(), 0, true };
        U64 type = 0;
        CHECK(!DefinitionRefs((U64)World()).Read(in, type));
    }

    // Six dense stops fit the 1 MiB network packet when the model name is
    // carried once. A seventh would disconnect peers at the receive limit.
    static U64 large[MAX_ELEMENTS];
    for (U64& model : large) model = (U64)host.types[0];
    alignas(8) static BYTE records[7][RECORD_BYTES];
    for (auto& stop : records)
        for (unsigned off : { 0u, HALF_BYTES + 0u })
            for (unsigned field : kHalfPtrs) SetVec(stop + off + field, large, sizeof(large));
    host.Bind(longName, "truck");
    Writer fits, tooLarge;
    SetVec(copyLine + LINE_RECORDS, records, 6 * RECORD_BYTES);
    CHECK(!Encode((U64)line, (U64)copyLine, fits));
    CHECK(fits.b.size() + 16 <= 1024 * 1024);
    SetVec(copyLine + LINE_RECORDS, records, sizeof(records));
    CHECK(Encode((U64)line, (U64)copyLine, tooLarge));
    // A refused edit still runs the window's local measurement reset.
    alignas(8) static BYTE vehicles[4097][0x670];
    static U64 fleet[4097];
    for (unsigned i = 0; i < 4097; ++i) {
        fleet[i] = (U64)vehicles[i];
        *(unsigned*)(fleet[i] + 0x66C) = i + 1;
    }
    SetVec(line + LINE_VEHICLES, fleet, sizeof(fleet));
    g_ready = 1;
    CHECK(LineAccept_Capture((U64)line, (U64)copyLine));
    for (U64 v : fleet) *(unsigned*)(v + 0x66C) = 0;
    LineAccept_RestoreMeasures();
    unsigned restored = 0;
    for (unsigned i = 0; i < 4097; ++i)
        if (*(unsigned*)(fleet[i] + 0x66C) == i + 1) ++restored;
    printf("%u of 4097 vehicle measurements restored after refusal\n", restored);
    CHECK(restored == 4097);
    if (failures) return 1;
    puts("Line cargo definitions passed.");
}
