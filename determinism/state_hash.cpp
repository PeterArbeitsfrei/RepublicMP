// SPDX-License-Identifier: GPL-3.0-only
// See state_hash.h.
#include "state_hash.h"
#include "../core/profile.h"
#include "../game/world.h"
#include "../lockstep/wallets.h"
#include "determinism.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <map>
#include <tuple>
#include <unordered_map>
#include <string>
#include <stddef.h>

#define WORLD_RVA 0x9D4F10

#define WORLD_DAY_OFFSET 0x590
#define WORLD_YEAR_OFFSET 0x594
#define WORLD_PROGRESS_OFFSET 0x59c
#define WORLD_USD_OFFSET 0x580
#define WORLD_RUB_OFFSET 0x588
#define WORLD_BUILDINGS_OFFSET 0x11B08
#define WORLD_VEHICLES_OFFSET 0x12810
#define WORLD_CITIZENS_OFFSET 0x126A8

#define BLD_INDEX_OFFSET 0x00
#define BLD_PAY_RUB_OFFSET 0x608
#define BLD_PAY_USD_OFFSET 0x609
#define BLD_STAGES_OFFSET 0x610
#define BLD_STAGE_SIZE 0x21B8
#define BLD_STOPPED_OFFSET 0x879
#define BLD_STORAGE_OFFSET 0x970
#define BLD_STORAGE_SLOT_SIZE 0xE0
#define BLD_WORKERS_OFFSET 0xBC0
#define BLD_PRODUCED_OFFSET 0xDE4

#define VEH_INDEX_OFFSET 0x04
#define VEH_CARGO_OFFSET 0x3B8
#define VEH_POS_OFFSET 0xDE0
#define VEH_TYPE_OFFSET 0x1708   // the vehicle type's record
#define VEH_TYPE_NAME 0x200      // a type's name
#define VEH_RECORDS 0x638        // one per stop, 0x198 bytes: the resources it takes at +8
#define VEH_STOPS 0x680
#define VEH_STATE 0x698
#define VEH_PATH 0x6A0
#define VEH_PATH_AT 0x700
#define TYPE_CLASS 0x8600
#define WASTE_CLASS 0x11
#define RECORD_BYTES 0x198
#define WORLD_RESOURCES_OFFSET 0xC2B0
#define RESOURCE_BYTES 0x340

#define CIT_HOME_OFFSET 0x20
#define CIT_AGE_OFFSET 0xD4
#define CIT_POS_OFFSET 0x620
#define CIT_PLACED_AGE 1.0f // a citizen in their first year may not be placed yet

#define ENTRY_SIZE 0x10        // {Resource*, float amount, float}
#define ENTRY_AMOUNT_OFFSET 0x08
#define MAX_OBJECTS 2000000    // sanity bound on any container
#define MAX_ENTRIES 4096
#define MAX_NAME 64

static void LoadSettings();

void StateHash_Bind(const ModHost* host)
{
    ModHost_Bind(host);
    LoadSettings();
}

// FNV-1a, 64 bit.
static inline void Mix(unsigned long long& h, const void* data, size_t n)
{
    const unsigned char* p = (const unsigned char*)data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
}
static inline void MixInt(unsigned long long& h, int v) { Mix(h, &v, sizeof(v)); }
static inline void MixFloat(unsigned long long& h, float v) { Mix(h, &v, sizeof(v)); }

static inline void MixName(unsigned long long& h, const char* s)
{
    for (int i = 0; i < MAX_NAME && s[i]; i++) Mix(h, &s[i], 1);
    Mix(h, "", 1);
}

static inline long long Count(BYTE* vec, long long elemSize)
{
    BYTE* b = *(BYTE**)vec;
    BYTE* e = *(BYTE**)(vec + 8);
    if (!b || e < b) return 0;
    long long n = (e - b) / elemSize;
    return n > MAX_OBJECTS ? 0 : n;
}

// Resource entries {Resource*, amount, x} of one vector: names and amounts.
static void MixEntries(unsigned long long& h, BYTE* vec, double& total)
{
    long long n = Count(vec, ENTRY_SIZE);
    if (n > MAX_ENTRIES) n = MAX_ENTRIES;
    BYTE* e = *(BYTE**)vec;
    MixInt(h, (int)n);
    for (long long i = 0; i < n; i++, e += ENTRY_SIZE) {
        const char* res = *(const char**)e;
        if (res) MixName(h, res);
        float amount = *(float*)(e + ENTRY_AMOUNT_OFFSET);
        MixFloat(h, amount);
        total += amount;
    }
}

// A resource by its place in the world's list (pointers differ between PCs).
static int ResourcePlace(BYTE* w, unsigned long long resource)
{
    unsigned long long first = *(unsigned long long*)(w + WORLD_RESOURCES_OFFSET);
    if (!resource || resource < first || (resource - first) % RESOURCE_BYTES) return -1;
    return (int)((resource - first) / RESOURCE_BYTES);
}

// A waste truck's job, what the waste searches read of it (19f5f0). Caller wraps in __try.
static void MixJob(unsigned long long& h, BYTE* w, BYTE* v)
{
    BYTE* type = *(BYTE**)(v + VEH_TYPE_OFFSET);
    if (!type || *(int*)(type + TYPE_CLASS) != WASTE_CLASS) return;
    MixInt(h, *(int*)(v + VEH_INDEX_OFFSET));
    MixInt(h, *(int*)(v + VEH_STATE));
    MixInt(h, *(int*)(v + VEH_PATH_AT));
    MixInt(h, (int)Count(v + VEH_PATH, 8));
    BYTE** stop = *(BYTE***)(v + VEH_STOPS);
    long long stops = Count(v + VEH_STOPS, 8);
    for (long long i = 0; i < stops && i < 256; i++) MixInt(h, stop[i] ? *(int*)(stop[i] + BLD_INDEX_OFFSET) : -1);
    BYTE* record = *(BYTE**)(v + VEH_RECORDS);
    long long records = Count(v + VEH_RECORDS, RECORD_BYTES);
    for (long long i = 0; i < records && i < 256; i++) {
        BYTE* r = record + i * RECORD_BYTES;
        BYTE* it = *(BYTE**)(r + 8);
        long long entries = Count(r + 8, 0x10);
        for (long long k = 0; k < entries && k < 256; k++) MixInt(h, ResourcePlace(w, *(unsigned long long*)(it + k * 0x10)));
        MixInt(h, -1);
    }
}

// A vehicle position that is no place on the map. On 2026-11-08 a small plane
// (passanger_small_2) held the bits of a heap pointer there on both PCs, a
// different pointer on each (x and y one pointer's halves), and the hash called
// it a desync: the game had copied it from freed memory, or never wrote it.
#define MAP_LIMIT 100000.0f
static bool PositionIsPlace(const float* p)
{
    for (int i = 0; i < 3; i++) {
        unsigned bits;
        memcpy(&bits, &p[i], 4);
        unsigned exponent = (bits >> 23) & 0xFF;
        if (exponent == 0xFF) return false;                    // inf, nan
        if (exponent == 0 && (bits & 0x7FFFFF)) return false;  // denormal
        if (p[i] > MAP_LIMIT || p[i] < -MAP_LIMIT) return false;
    }
    return true;
}

// Two new buildings can have the same progress, workers and stock even if
// their places in the list are reversed. Compare the place and category the
// commands use (game/world.h), and what the site itself is to do. The build
// menu and, in Republics, the balance on screen belong to this PC.
static bool HasStages(const BYTE* b, float progress)
{
    if (!(progress >= 0.0f && progress < 1.0f)) return false;
    const uintptr_t* stages = (const uintptr_t*)(b + BLD_STAGES_OFFSET);
    return stages[0] && stages[1] > stages[0] && (stages[1] - stages[0]) % BLD_STAGE_SIZE == 0;
}

// Use the same eligibility, rounding and boolean normalization for the hash,
// the live desync log and the two-run probe. Caller supplies a zeroed record.
static void ReadConstruction(const BYTE* b, int& category, ConstructionRecord& site)
{
    // A network site can hold a float where a building has its type pointer (site_watch).
    uintptr_t type = *(const uintptr_t*)(b + GAME_BUILDING_TYPE_OFFSET);
    if (!(type >> 32) && !Host_LowHeapPointer(type)) return;
    if (type > UINTPTR_MAX - GAME_TYPE_CATEGORY_OFFSET) return;
    int value;
    if (!ReadProcessMemory(GetCurrentProcess(), (const void*)(type + GAME_TYPE_CATEGORY_OFFSET),
                           &value, sizeof(value), nullptr) || value < 0) return;
    category = value;
    const float* pos = (const float*)(b + GAME_BUILDING_POS_OFFSET);
    if (!PositionIsPlace(pos)) return;
    for (int i = 0; i < 3; i++) site.dm[i] = (int)roundf(pos[i] * 10.0f);
    site.rubles = b[BLD_PAY_RUB_OFFSET] != 0;
    site.dollars = b[BLD_PAY_USD_OFFSET] != 0;
    site.stopped = b[BLD_STOPPED_OFFSET] != 0;
    site.valid = true;
}

static void MixConstruction(unsigned long long& h, const BYTE* b, float progress)
{
    if (!HasStages(b, progress)) return;
    int category = -1;
    ConstructionRecord site = {};
    ReadConstruction(b, category, site);
    if (!site.valid) return;
    MixInt(h, category);
    for (int value : site.dm) MixInt(h, value);
    MixInt(h, (site.rubles ? 1 : 0) | (site.dollars ? 2 : 0) | (site.stopped ? 4 : 0));
}

bool StateHash_Compute(StateSummary* out)
{
    memset(out, 0, sizeof(*out));
    const unsigned long long seed = 0xcbf29ce484222325ull;
    out->hashClock = out->hashBuildings = out->hashVehicles = out->hashCitizens = out->hashJobs = seed;
    BYTE* w = g_exeBase + WORLD_RVA;
    __try {
        out->day = *(int*)(w + WORLD_DAY_OFFSET);
        out->year = *(int*)(w + WORLD_YEAR_OFFSET);
        out->dayProgress = *(float*)(w + WORLD_PROGRESS_OFFSET);
        out->usd = *(double*)(w + WORLD_USD_OFFSET);
        out->rub = *(double*)(w + WORLD_RUB_OFFSET);
        // In Republics the balances hold this PC's own account: they differ by design.
        Wallets_Read(&out->rub, &out->usd, &out->rub2, &out->usd2);
        Mix(out->hashClock, &out->usd2, sizeof(double));
        Mix(out->hashClock, &out->rub2, sizeof(double));
        MixInt(out->hashClock, out->day);
        MixInt(out->hashClock, out->year);
        MixFloat(out->hashClock, out->dayProgress);
        Mix(out->hashClock, &out->usd, sizeof(double));
        Mix(out->hashClock, &out->rub, sizeof(double));

        BYTE* bvec = w + WORLD_BUILDINGS_OFFSET;
        long long nb = Count(bvec, 8);
        if (nb == 0 && *(void**)bvec == nullptr) return false; // no world
        out->buildings = (int)nb;
        BYTE** bl = *(BYTE***)bvec;
        for (long long i = 0; i < nb; i++) {
            BYTE* b = bl[i];
            if (!b) { MixInt(out->hashBuildings, -1); continue; }
            MixInt(out->hashBuildings, *(int*)(b + BLD_INDEX_OFFSET));
            float progress = *(float*)(b + GAME_BUILDING_PROGRESS_OFFSET);
            MixFloat(out->hashBuildings, progress);
            MixConstruction(out->hashBuildings, b, progress);
            float produced = *(float*)(b + BLD_PRODUCED_OFFSET);
            MixFloat(out->hashBuildings, produced);
            out->productionTotal += produced;
            MixInt(out->hashBuildings, (int)Count(b + BLD_WORKERS_OFFSET, 8));
            BYTE* slots = *(BYTE**)(b + BLD_STORAGE_OFFSET);
            long long ns = Count(b + BLD_STORAGE_OFFSET, BLD_STORAGE_SLOT_SIZE);
            if (ns > 64) ns = 64;
            for (long long s = 0; s < ns; s++)
                MixEntries(out->hashBuildings, slots + s * BLD_STORAGE_SLOT_SIZE, out->storageTotal);
        }

        long long nv = Count(w + WORLD_VEHICLES_OFFSET, 8);
        out->vehicles = (int)nv;
        BYTE** vl = *(BYTE***)(w + WORLD_VEHICLES_OFFSET);
        for (long long i = 0; i < nv; i++) {
            BYTE* v = vl[i];
            if (!v) { MixInt(out->hashVehicles, -1); continue; }
            MixInt(out->hashVehicles, *(int*)(v + VEH_INDEX_OFFSET));
            // Not a place: whatever the bytes are, they are not the game's to compare.
            if (PositionIsPlace((const float*)(v + VEH_POS_OFFSET))) Mix(out->hashVehicles, v + VEH_POS_OFFSET, 12);
            else MixInt(out->hashVehicles, -2);
            MixEntries(out->hashVehicles, v + VEH_CARGO_OFFSET, out->cargoTotal);
            MixJob(out->hashJobs, w, v);
        }

        long long nc = Count(w + WORLD_CITIZENS_OFFSET, 8);
        out->citizens = (int)nc;
        BYTE** cl = *(BYTE***)(w + WORLD_CITIZENS_OFFSET);
        for (long long i = 0; i < nc; i++) {
            BYTE* c = cl[i];
            if (!c) { MixInt(out->hashCitizens, -1); continue; }
            BYTE* home = *(BYTE**)(c + CIT_HOME_OFFSET);
            MixInt(out->hashCitizens, home ? *(int*)(home + BLD_INDEX_OFFSET) : -1);
            float age = *(float*)(c + CIT_AGE_OFFSET);
            MixFloat(out->hashCitizens, age);
            out->ageTotal += age;
            // A citizen without a home, or in their first year, may not be
            // placed yet: its position bytes are whatever the heap held (the
            // object is not zeroed when made).
            if (home && age >= CIT_PLACED_AGE) Mix(out->hashCitizens, c + CIT_POS_OFFSET, 12);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Vehicle watch: the moment a vehicle's position stops being a place
// ---------------------------------------------------------------------------

#define VEH_NODE_OFFSET 0xD60    // C3D_NODE: matrix +0 (translation row +0x30), position +0x80
#define VEH_OUTSIDE_OFFSET 0x13D8
#define VEH_OUTSIDE_FLAG 0x13E8
#define TYPE_KIND_OFFSET 0x294   // 8 airplane, 10 helicopter
#define WATCH_RAW 8              // qwords from +0xDC0
#define WATCH_LINES 60
#define VEH_SPEED_OFFSET 0xD24   // current speed (SoylentGreed's vehicles.md)
#define VEH_TARGET_OFFSET 0xD28  // target speed
#define VEH_EASE_OFFSET 0x1778   // eased toward a random number, at a rate from the speed
#define HISTORY_EVERY 5
#define HISTORY_KEPT 30          // 150 ticks: the report comes a few ticks after its hash
#define HISTORY_DUMPED 12        // the 60 ticks up to the hash

struct VehicleSnap {
    BYTE* v;
    int id, kind, state, pathAt;
    long long path;
    unsigned long long outside;
    int outsideFlag;
    float speed, target, ease;
    float pos[3], row3[3];
    unsigned long long raw[WATCH_RAW];
    char type[MAX_NAME];
};

// One vehicle's fields; false when a read faulted.
static bool SnapVehicle(BYTE* v, VehicleSnap* s)
{
    __try {
        memset(s, 0, sizeof(*s));
        s->v = v;
        s->id = *(int*)(v + VEH_INDEX_OFFSET);
        memcpy(s->pos, v + VEH_POS_OFFSET, 12);
        memcpy(s->row3, v + VEH_NODE_OFFSET + 0x30, 12);
        memcpy(s->raw, v + VEH_POS_OFFSET - 0x20, sizeof(s->raw));
        s->state = *(int*)(v + VEH_STATE);
        s->path = Count(v + VEH_PATH, 8);
        s->pathAt = *(int*)(v + VEH_PATH_AT);
        s->outside = *(unsigned long long*)(v + VEH_OUTSIDE_OFFSET);
        s->outsideFlag = *(BYTE*)(v + VEH_OUTSIDE_FLAG);
        s->speed = *(float*)(v + VEH_SPEED_OFFSET);
        s->target = *(float*)(v + VEH_TARGET_OFFSET);
        s->ease = *(float*)(v + VEH_EASE_OFFSET);
        BYTE* type = *(BYTE**)(v + VEH_TYPE_OFFSET);
        s->kind = type ? *(int*)(type + TYPE_KIND_OFFSET) : -1;
        if (type) {
            const char* name = (const char*)(type + VEH_TYPE_NAME);
            int i = 0;
            for (; i < MAX_NAME - 1 && name[i]; i++) s->type[i] = name[i];
            s->type[i] = 0;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The vehicle list as it is now; false when it could not be read.
static bool ListVehicles(BYTE*** list, long long* n)
{
    __try {
        BYTE* w = g_exeBase + WORLD_RVA;
        *n = Count(w + WORLD_VEHICLES_OFFSET, 8);
        *list = *(BYTE***)(w + WORLD_VEHICLES_OFFSET);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Watched {
    float pos[3];               // the last place seen
    unsigned long long tick;    // when
    unsigned long long badSince;
    bool good, bad;
    unsigned seen;
};
static std::unordered_map<BYTE*, Watched> g_watched;
static void KeepHistory(unsigned long long tick, BYTE** list, long long n);
static unsigned g_watchRound = 0;
static int g_watchLines = 0;
static SRWLOCK g_watchLock = SRWLOCK_INIT;

static void LogBad(const char* phase, unsigned long long tick, long long index, const VehicleSnap& s, const Watched& w)
{
    char raw[WATCH_RAW * 17 + 1];
    int used = 0;
    for (int i = 0; i < WATCH_RAW; i++)
        used += _snprintf_s(raw + used, sizeof(raw) - used, _TRUNCATE, "%s%016llX", i ? " " : "", s.raw[i]);
    char last[96] = "never one";
    if (w.good) _snprintf_s(last, sizeof(last), _TRUNCATE, "(%.9g, %.9g, %.9g) at tick %llu", w.pos[0], w.pos[1], w.pos[2], w.tick);
    Logf("republicmp  VEHICLE_WATCH: %s tick %llu: vehicle %lld (id %d, %s, kind %d) at (%.9g, %.9g, %.9g), no place; "
         "last place %s; state %d, path %lld at %d, outside %llX/%d, node row 3 (%.9g, %.9g, %.9g), +DC0: %s",
         phase, tick, index, s.id, s.type, s.kind, s.pos[0], s.pos[1], s.pos[2], last, s.state, s.path, s.pathAt,
         s.outside, s.outsideFlag, s.row3[0], s.row3[1], s.row3[2], raw);
}

void StateHash_WatchVehicles(const char* phase, unsigned long long tick, bool keepHistory)
{
    BYTE** list = nullptr;
    long long n = 0;
    if (!ListVehicles(&list, &n) || !list) return;
    AcquireSRWLockExclusive(&g_watchLock);
    unsigned round = ++g_watchRound;
    for (long long i = 0; i < n; i++) {
        VehicleSnap s;
        if (!list[i] || !SnapVehicle(list[i], &s)) continue;
        Watched& w = g_watched[list[i]];
        w.seen = round;
        if (PositionIsPlace(s.pos)) {
            if (w.bad && g_watchLines < WATCH_LINES) {
                g_watchLines++;
                Logf("republicmp  VEHICLE_WATCH: %s tick %llu: vehicle %lld (id %d, %s) at a place again (%.9g, %.9g, %.9g) after %llu tick(s); state %d, path %lld at %d, outside %llX/%d",
                     phase, tick, i, s.id, s.type, s.pos[0], s.pos[1], s.pos[2], tick - w.badSince, s.state, s.path, s.pathAt,
                     s.outside, s.outsideFlag);
            }
            memcpy(w.pos, s.pos, sizeof(w.pos));
            w.tick = tick;
            w.good = true;
            w.bad = false;
        } else if (!w.bad) {
            w.bad = true;
            w.badSince = tick;
            if (g_watchLines < WATCH_LINES) {
                g_watchLines++;
                LogBad(phase, tick, i, s, w);
            }
        }
    }
    for (auto it = g_watched.begin(); it != g_watched.end();)
        it = it->second.seen == round ? std::next(it) : g_watched.erase(it);
    if (keepHistory && tick % HISTORY_EVERY == 0) KeepHistory(tick, list, n);
    ReleaseSRWLockExclusive(&g_watchLock);
}

// Every vehicle every few ticks: a desync report shows the tick and the field a
// vehicle parted on (2026-11-08: a train 0.47 m apart, its +1778 too, with every
// random draw counted alike - a speed apart, from what is not known).
struct HistoryEntry {
    int id, kind, state, pathAt;
    float pos[3], speed, target, ease;
    unsigned long long flags;    // +13d8..+13df
    unsigned digest;
};
struct HistoryPoint {
    unsigned long long tick = 0;
    std::vector<HistoryEntry> entries;
};
static HistoryPoint g_history[HISTORY_KEPT];

static void KeepHistory(unsigned long long tick, BYTE** list, long long n)
{
    HistoryPoint& p = g_history[(tick / HISTORY_EVERY) % HISTORY_KEPT];
    p.tick = tick;
    p.entries.clear();
    for (long long i = 0; i < n; i++) {
        VehicleSnap s;
        if (!list[i] || !SnapVehicle(list[i], &s)) continue;
        HistoryEntry e = {};
        e.id = s.id;
        e.kind = s.kind;
        e.state = s.state;
        e.pathAt = s.pathAt;
        memcpy(e.pos, s.pos, sizeof(e.pos));
        e.speed = s.speed;
        e.target = s.target;
        e.ease = s.ease;
        e.flags = s.outside;
        unsigned long long h = 0xcbf29ce484222325ull;
        Mix(h, &e, offsetof(HistoryEntry, digest));
        e.digest = (unsigned)(h ^ (h >> 32));
        p.entries.push_back(e);
    }
}

void StateHash_WatchReset()
{
    AcquireSRWLockExclusive(&g_watchLock);
    g_watched.clear();
    g_watchLines = 0;
    for (HistoryPoint& p : g_history) {
        p.tick = 0;
        p.entries.clear();
    }
    ReleaseSRWLockExclusive(&g_watchLock);
}

static bool IsRail(int kind) { return kind >= 3 && kind <= 5; }

void StateHash_VehicleHistoryLines(unsigned long long tick, std::vector<std::string>& out)
{
    AcquireSRWLockShared(&g_watchLock);
    // The kept points up to the tick, oldest first.
    std::vector<const HistoryPoint*> points;
    for (unsigned long long t = tick - tick % HISTORY_EVERY, k = 0; k < HISTORY_DUMPED && t > 0; k++, t -= HISTORY_EVERY) {
        const HistoryPoint& p = g_history[(t / HISTORY_EVERY) % HISTORY_KEPT];
        if (p.tick == t) points.insert(points.begin(), &p);
    }
    char line[512];
    if (points.empty()) {
        out.push_back("vehicle history: none kept");
        ReleaseSRWLockShared(&g_watchLock);
        return;
    }
    int used = _snprintf_s(line, sizeof(line), _TRUNCATE, "vehicle history, each %d ticks (H id kind digest per tick:", HISTORY_EVERY);
    for (const HistoryPoint* p : points) used += _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " %llu", p->tick);
    _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, "%s", "); moving rail vehicles: HV id tick x y z speed target +1778 state path-at +13d8");
    out.push_back(line);
    // By id, in the last point's order.
    const HistoryPoint* last = points.back();
    for (const HistoryEntry& e : last->entries) {
        used = _snprintf_s(line, sizeof(line), _TRUNCATE, "H %d %d", e.id, e.kind);
        bool moving = false;
        for (const HistoryPoint* p : points) {
            const HistoryEntry* f = nullptr;
            for (const HistoryEntry& g : p->entries)
                if (g.id == e.id) { f = &g; break; }
            if (f && f->speed != 0.0f) moving = true;
            used += f ? _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " %08X", f->digest)
                      : _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " -");
        }
        out.push_back(line);
        if (!IsRail(e.kind) || !moving) continue;
        for (const HistoryPoint* p : points)
            for (const HistoryEntry& g : p->entries)
                if (g.id == e.id) {
                    _snprintf_s(line, sizeof(line), _TRUNCATE, "HV %d %llu %.9g %.9g %.9g %.9g %.9g %.9g %d %d %016llX", g.id, p->tick,
                                g.pos[0], g.pos[1], g.pos[2], g.speed, g.target, g.ease, g.state, g.pathAt, g.flags);
                    out.push_back(line);
                    break;
                }
    }
    ReleaseSRWLockShared(&g_watchLock);
}

// ---------------------------------------------------------------------------
// Per-object records (probe)
// ---------------------------------------------------------------------------

#define BLD_TYPE_OFFSET 0x318
#define BLD_POS_OFFSET 0x3A0
#define TYPE_CATEGORY_OFFSET 0x360
#define BLD_FIELD_CATEGORY 8
#define BLD_FIELD_WORK_OFFSET 0xE34
#define VEH_WANDER_OFFSET 0x1778
#define VEH_STATIONS_OFFSET 0x680

static long long ListCount(int listOffset)
{
    __try {
        return Count(g_exeBase + WORLD_RVA + listOffset, 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static bool FillBuildings(BuildingRecord* out, long long n)
{
    __try {
        BYTE** bl = *(BYTE***)(g_exeBase + WORLD_RVA + WORLD_BUILDINGS_OFFSET);
        for (long long i = 0; i < n; i++) {
            BuildingRecord& r = out[i];
            memset(&r, 0, sizeof(r));
            BYTE* b = bl[i];
            if (!b) { r.index = -1; r.category = -2; continue; }
            r.index = *(int*)(b + BLD_INDEX_OFFSET);
            memcpy(r.pos, b + BLD_POS_OFFSET, 12);
            r.progress = *(float*)(b + GAME_BUILDING_PROGRESS_OFFSET);
            r.category = -1;
            if (HasStages(b, r.progress)) {
                ReadConstruction(b, r.category, r.site);
            } else {
                BYTE* type = *(BYTE**)(b + BLD_TYPE_OFFSET);
                if (type) r.category = *(int*)(type + TYPE_CATEGORY_OFFSET);
            }
            r.produced = *(float*)(b + BLD_PRODUCED_OFFSET);
            r.workers = (int)Count(b + BLD_WORKERS_OFFSET, 8);
            unsigned long long h = 0xcbf29ce484222325ull;
            BYTE* slots = *(BYTE**)(b + BLD_STORAGE_OFFSET);
            long long ns = Count(b + BLD_STORAGE_OFFSET, BLD_STORAGE_SLOT_SIZE);
            if (ns > 64) ns = 64;
            for (long long s = 0; s < ns; s++) {
                double amount = 0;
                MixEntries(h, slots + s * BLD_STORAGE_SLOT_SIZE, amount);
                if (s < RECORD_SLOTS) {
                    r.slotEntries[s] = (int)Count(slots + s * BLD_STORAGE_SLOT_SIZE, ENTRY_SIZE);
                    r.slotAmount[s] = (float)amount;
                }
            }
            r.slots = (int)ns;
            r.storage = h;
            if (r.category == BLD_FIELD_CATEGORY) memcpy(r.field, b + BLD_FIELD_WORK_OFFSET, sizeof(r.field));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

static bool FillCitizens(CitizenRecord* out, long long n)
{
    __try {
        BYTE** cl = *(BYTE***)(g_exeBase + WORLD_RVA + WORLD_CITIZENS_OFFSET);
        for (long long i = 0; i < n; i++) {
            CitizenRecord& r = out[i];
            memset(&r, 0, sizeof(r));
            BYTE* c = cl[i];
            if (!c) { r.home = -2; continue; }
            BYTE* home = *(BYTE**)(c + CIT_HOME_OFFSET);
            r.home = home ? *(int*)(home + BLD_INDEX_OFFSET) : -1;
            r.age = *(float*)(c + CIT_AGE_OFFSET);
            if (home && r.age >= CIT_PLACED_AGE) memcpy(r.pos, c + CIT_POS_OFFSET, 12); // not placed yet: left 0
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

static bool FillVehicles(VehicleRecord* out, long long n)
{
    __try {
        BYTE** vl = *(BYTE***)(g_exeBase + WORLD_RVA + WORLD_VEHICLES_OFFSET);
        for (long long i = 0; i < n; i++) {
            VehicleRecord& r = out[i];
            memset(&r, 0, sizeof(r));
            BYTE* v = vl[i];
            if (!v) { r.index = -1; continue; }
            r.index = *(int*)(v + VEH_INDEX_OFFSET);
            memcpy(r.pos, v + VEH_POS_OFFSET, 12);
            unsigned long long h = 0xcbf29ce484222325ull;
            double unused = 0;
            MixEntries(h, v + VEH_CARGO_OFFSET, unused);
            r.cargo = h;
            r.wander = *(float*)(v + VEH_WANDER_OFFSET);
            r.stops = (int)Count(v + VEH_STATIONS_OFFSET, 8);
            if (const char* name = *(const char**)(v + VEH_TYPE_OFFSET)) {
                name += VEH_TYPE_NAME;
                for (int k = 0; k < (int)sizeof(r.type) - 1 && name[k]; k++) r.type[k] = name[k];
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool StateHash_VehicleRecords(std::vector<VehicleRecord>& out)
{
    long long n = ListCount(WORLD_VEHICLES_OFFSET);
    if (n < 0) return false;
    out.resize((size_t)n);
    return n == 0 || FillVehicles(out.data(), n);
}

bool StateHash_BuildingRecords(std::vector<BuildingRecord>& out)
{
    long long n = ListCount(WORLD_BUILDINGS_OFFSET);
    if (n < 0) return false;
    out.resize((size_t)n);
    return n == 0 || FillBuildings(out.data(), n);
}

bool StateHash_CitizenRecords(std::vector<CitizenRecord>& out)
{
    long long n = ListCount(WORLD_CITIZENS_OFFSET);
    if (n < 0) return false;
    out.resize((size_t)n);
    return n == 0 || FillCitizens(out.data(), n);
}

unsigned long long StateHash_All(const StateSummary& s)
{
    unsigned long long h = 0xcbf29ce484222325ull;
    Mix(h, &s.hashClock, 8);
    Mix(h, &s.hashBuildings, 8);
    Mix(h, &s.hashVehicles, 8);
    Mix(h, &s.hashCitizens, 8);
    Mix(h, &s.hashJobs, 8);
    return h;
}

// Stock changes outside the common tick are suspicious even when the resource
// window only appears to display data. Capture exact entries, not just slot
// sums, so a transfer between entries cannot cancel out in the diagnostic.
static volatile LONG g_storageTrace = 0;
static volatile LONG g_storageUiLogs = 0;
static volatile LONG g_recipeLogs = 0;
static volatile LONG g_reportLoads = -1; // Determinism_WorldLoads() the report budgets belong to
#define MAX_STORAGE_RECORDS 131072
#define RECIPE_LOG_LINES 256 // per command: a placement writes about a dozen, a group tool can write thousands

// The report budgets are a session's: every world load (a session's start, a
// re-sync) gives them back, so a desync late in a long game still has its lines.
static void ReportBudgetsForThisWorld()
{
    LONG loads = (LONG)Determinism_WorldLoads();
    if (InterlockedExchange(&g_reportLoads, loads) == loads) return;
    InterlockedExchange(&g_storageUiLogs, 0);
    InterlockedExchange(&g_recipeLogs, 0);
}

// Read once at bind, like the money and construction diagnostics. A missing
// key keeps the expensive resource trace off; only an explicit toggle saves it.
static void LoadSettings()
{
    InterlockedExchange(&g_storageTrace, Profile_GetInt("debug", "storage_trace", 0) != 0 ? 1 : 0);
}

bool StateHash_GetStorageTrace()
{
    return InterlockedCompareExchange(&g_storageTrace, 0, 0) != 0;
}

void StateHash_SetStorageTrace(bool on)
{
    InterlockedExchange(&g_storageUiLogs, 0);
    InterlockedExchange(&g_recipeLogs, 0);
    InterlockedExchange(&g_storageTrace, on ? 1 : 0);
    Profile_SetInt("debug", "storage_trace", on ? 1 : 0);
}

// No C++ allocation inside the protected reader. The second pass refuses a
// changed list shape rather than leaving a partially filled snapshot usable.
// Refuse malformed diagnostic vectors without raising an access violation:
// the loader has a limited crash-report budget, which diagnostics must not use.
static bool RecordVector(BYTE* at, size_t stride, long long max, BYTE** begin, long long* count)
{
    uintptr_t v[2] = {};
    SIZE_T done = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), at, v, sizeof(v), &done) || done != sizeof(v)) return false;
    if (!v[0] && !v[1]) { *begin = nullptr; *count = 0; return true; }
    if (!v[0] || v[1] < v[0] || (v[1] - v[0]) % stride || (v[1] - v[0]) / stride > (unsigned long long)max) return false;
    if (v[1] > v[0] && !ReadablePtr((void*)v[0], v[1] - v[0])) return false;
    *begin = (BYTE*)v[0];
    *count = (long long)((v[1] - v[0]) / stride);
    return true;
}

static long long ResourceSize(bool recipe)
{
    __try {
        BYTE* raw = nullptr;
        long long nb = 0, total = 0;
        if (!RecordVector(g_exeBase + WORLD_RVA + WORLD_BUILDINGS_OFFSET, 8, MAX_OBJECTS, &raw, &nb)) return -1;
        BYTE** bl = (BYTE**)raw;
        for (long long i = 0; i < nb; i++) {
            BYTE* b = bl[i];
            if (!b) continue;
            const int offset = recipe ? BLD_STAGES_OFFSET : BLD_STORAGE_OFFSET;
            const int stride = recipe ? BLD_STAGE_SIZE : BLD_STORAGE_SLOT_SIZE;
            BYTE* slots = nullptr;
            long long ns = 0;
            if (!RecordVector(b + offset, stride, recipe ? 16 : RECORD_SLOTS, &slots, &ns)) return -1;
            for (long long s = 0; s < ns; s++) {
                BYTE* entries = nullptr;
                long long n = 0;
                if (!RecordVector(slots + s * stride + (recipe ? 8 : 0), ENTRY_SIZE, MAX_ENTRIES, &entries, &n) ||
                    total + n > MAX_STORAGE_RECORDS) return -1;
                total += n;
            }
        }
        return total;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

static bool FillResources(StorageRecord* out, size_t size, bool recipe)
{
    __try {
        BYTE* raw = nullptr;
        long long nb = 0;
        if (!RecordVector(g_exeBase + WORLD_RVA + WORLD_BUILDINGS_OFFSET, 8, MAX_OBJECTS, &raw, &nb)) return false;
        BYTE** bl = (BYTE**)raw;
        size_t used = 0;
        for (long long i = 0; i < nb; i++) {
            BYTE* b = bl[i];
            if (!b) continue;
            const int offset = recipe ? BLD_STAGES_OFFSET : BLD_STORAGE_OFFSET;
            const int stride = recipe ? BLD_STAGE_SIZE : BLD_STORAGE_SLOT_SIZE;
            BYTE* slots = nullptr;
            long long ns = 0;
            if (!RecordVector(b + offset, stride, recipe ? 16 : RECORD_SLOTS, &slots, &ns)) return false;
            for (long long s = 0; s < ns; s++) {
                BYTE* slot = slots + s * stride + (recipe ? 8 : 0);
                long long n = 0;
                BYTE* entries = nullptr;
                if (!RecordVector(slot, ENTRY_SIZE, MAX_ENTRIES, &entries, &n)) return false;
                for (long long e = 0; e < n; e++) {
                    if (used >= size) return false;
                    StorageRecord& v = out[used++];
                    memset(&v, 0, sizeof(v));
                    v.object = (unsigned long long)(uintptr_t)b;
                    v.building = *(int*)(b + BLD_INDEX_OFFSET);
                    v.ordinal = (int)i;
                    v.slot = (int)s;
                    v.entry = (int)e;
                    const char* name = *(const char**)(entries + e * ENTRY_SIZE);
                    if (name) {
                        if (!ReadablePtr(name, MAX_NAME)) return false;
                        for (int k = 0; k < MAX_NAME && name[k]; k++) {
                            unsigned char c = (unsigned char)name[k];
                            v.resource[k] = c >= 32 && c < 127 ? (char)c : '?';
                        }
                    }
                    memcpy(&v.amount, entries + e * ENTRY_SIZE + ENTRY_AMOUNT_OFFSET, 4);
                    if (recipe) memcpy(&v.required, entries + e * ENTRY_SIZE + 12, 4);
                }
            }
        }
        return used == size;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool StateHash_StorageRecords(std::vector<StorageRecord>& out)
{
    long long n = ResourceSize(false);
    if (n < 0) { out.clear(); return false; }
    out.resize((size_t)n);
    if (FillResources(out.data(), out.size(), false)) return true;
    out.clear();
    return false;
}

void StateHash_LogStorageUi(const std::vector<StorageRecord>& before, unsigned long long tick)
{
    if (!StateHash_GetStorageTrace()) return;
    ReportBudgetsForThisWorld();
    if (InterlockedCompareExchange(&g_storageUiLogs, 0, 0) >= 32) return;
    std::vector<StorageRecord> after;
    if (!StateHash_StorageRecords(after)) return;
    if (before.size() != after.size()) {
        if (InterlockedIncrement(&g_storageUiLogs) <= 32)
            Logf("republicmp  STORAGE_UI: after tick %llu entry count changed %zu -> %zu", tick, before.size(), after.size());
        return;
    }
    for (size_t i = 0; i < before.size(); i++) {
        const StorageRecord& a = before[i];
        const StorageRecord& b = after[i];
        if (a.object != b.object || a.slot != b.slot || a.entry != b.entry || strcmp(a.resource, b.resource)) {
            if (InterlockedIncrement(&g_storageUiLogs) <= 32)
                Logf("republicmp  STORAGE_UI: after tick %llu entry identity/order changed at record %zu", tick, i);
            return;
        }
        unsigned oldBits = 0, newBits = 0;
        memcpy(&oldBits, &a.amount, 4);
        memcpy(&newBits, &b.amount, 4);
        if (oldBits == newBits) continue;
        LONG line = InterlockedIncrement(&g_storageUiLogs);
        if (line > 32) return;
        Logf("republicmp  STORAGE_UI: after tick %llu building %d slot %d entry %d [%s] %.9g (%08X) -> %.9g (%08X)%s",
             tick, a.building, a.slot, a.entry, a.resource, a.amount, oldBits, b.amount, newBits,
             line == 32 ? " - UI report limit reached; toggle storage trace to reset" : "");
    }
}

// Network construction objects keep a recipe in +610 even without a building
// type. 159070 later charges from each material entry's +c; equal progress
// hashes do not prove these requirements match. Capture command-side changes
// before paid construction consumes them (by SoylentGreed, stage layout).
bool StateHash_RecipeRecords(std::vector<StorageRecord>& out)
{
    long long n = ResourceSize(true);
    if (n < 0) { out.clear(); return false; }
    out.resize((size_t)n);
    if (FillResources(out.data(), out.size(), true)) return true;
    out.clear();
    return false;
}

// Saving can leave multiple native building indices at zero until the next
// simulation pass. Compare before/after snapshots by this process's object
// identity instead; log the list ordinal so both PCs can name those objects.
// No saved pointer is dereferenced after the snapshot or used across PCs.
using RecipeIdentity = std::tuple<unsigned long long, int, int>;
static RecipeIdentity RecipeKey(const StorageRecord& r)
{
    return std::make_tuple(r.object, r.slot, r.entry);
}

void StateHash_LogRecipeChanges(const std::vector<StorageRecord>& before, unsigned seq, unsigned long long tick)
{
    if (!StateHash_GetStorageTrace()) return;
    // The budget is one command's: no session ever runs out of it, and one
    // command that starts hundreds of sites cannot flood the log.
    InterlockedExchange(&g_recipeLogs, 0);
    std::vector<StorageRecord> after;
    if (!StateHash_RecipeRecords(after)) return;
    std::map<RecipeIdentity, const StorageRecord*> old;
    for (const StorageRecord& r : before) old.emplace(RecipeKey(r), &r);
    for (const StorageRecord& r : after) {
        const StorageRecord* was = nullptr;
        auto found = old.find(RecipeKey(r));
        if (found != old.end() && !strcmp(found->second->resource, r.resource)) was = found->second;
        unsigned bits = 0, oldBits = 0;
        memcpy(&bits, &r.required, 4);
        if (was) memcpy(&oldBits, &was->required, 4);
        if (was && bits == oldBits) continue;
        LONG line = InterlockedIncrement(&g_recipeLogs);
        if (line > RECIPE_LOG_LINES) return;
        Logf("republicmp  CONSTRUCTION_RECIPE: command #%u after tick %llu building %d list #%d stage %d entry %d [%s] required %.9g (%08X), %s %.9g (%08X)%s",
             seq, tick, r.building, r.ordinal, r.slot, r.entry, r.resource, r.required, bits, was ? "previous" : "new entry; previous",
             was ? was->required : 0.0f, oldBits, line == RECIPE_LOG_LINES ? " - the rest of this command's recipes left out" : "");
    }
}
