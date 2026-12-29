// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\purchase_catalog.cpp /link /OPT:REF
// purchase_catalog.exe
// A licence uses the same Buy capture and type lookup as vehicles, without engine calls.
#define NOMINMAX
#include "../lockstep/purchase.cpp"
#include "../lockstep/lockstep_net.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
void Logf(const char*, ...) {}
bool Commands_BuildingInArea(unsigned long long) { return true; }
bool Commands_TakeLocal() { return false; }
bool Commands_TakeUi() { return false; }
void Commands_Submit(int, const void*, size_t) { abort(); }
// Any engine or transport calls outside the hello are unexpected.
bool StateHash_BuildingRecords(std::vector<BuildingRecord>&) { abort(); }
bool StateHash_CitizenRecords(std::vector<CitizenRecord>&) { abort(); }
bool StateHash_VehicleRecords(std::vector<VehicleRecord>&) { abort(); }
bool StateHash_GetStorageTrace() { abort(); }
bool StateHash_StorageRecords(std::vector<StorageRecord>&) { abort(); }
const char* Profile_GetNick() { abort(); }
int Profile_GetInt(const char*, const char*, int) { abort(); }
void Profile_SetInt(const char*, const char*, int) { abort(); }
bool Determinism_SiteCounts(int, std::vector<DetSiteCount>&) { abort(); }
bool NetworkInit() { abort(); }
NetLink NetworkListen(unsigned short, int) { abort(); }
NetLink NetworkAcceptReady(NetLink, DWORD, DWORD) { abort(); }
void NetworkSetTimeouts(NetLink, DWORD) { abort(); }
void NetworkSetMessageLink(NetLink, DWORD) { abort(); }
void NetworkPeerAddress(NetLink, char*, size_t) { abort(); }
NetLink NetworkConnect(const char*, unsigned short, DWORD, DWORD, volatile bool*) { abort(); }
void NetworkShutdown(NetLink) { abort(); }
void NetworkClose(NetLink) { abort(); }
WorkshopContent Workshop_Content() { abort(); }
bool SaveSync_GetDlcCheck() { abort(); }
void CitizenTrace_Dump(ULONGLONG, ULONGLONG) { abort(); }
void Determinism_DumpMoneyTrace(ULONGLONG) { abort(); }
void StateHash_VehicleHistoryLines(ULONGLONG, std::vector<std::string>&) { abort(); }
void Presence_Receive(int, int, const float*, const char*) { abort(); }
void Chat_Receive(int, const char*, const char*) { abort(); }
void Commands_SubmitRemote(int, int, const void*, size_t) { abort(); }
void Commands_Receive(int, int, ULONGLONG, const void*, size_t) { abort(); }

struct Game {
    alignas(8) BYTE image[WORLD_RVA + 0x15000], types[2 * TYPE_STRIDE], depot[0x400], window[WINDOW_BYTES];
    BYTE* buildings[1] = {depot};
    BYTE* World() { return image + WORLD_RVA; }
    BYTE* Type(unsigned i) { return types + i * TYPE_STRIDE; }
    double& Money() { return *(double*)(World() + RUBLES_OFFSET); }
    float& Spent() { return *(float*)(World() + TOTAL_RUBLES_OFFSET); }
    void Init(const char* first, const char* second)
    {
        memset(types, 0, sizeof(types));
        strcpy_s((char*)Type(0) + 0x200, 64, first);
        if (second) strcpy_s((char*)Type(1) + 0x200, 64, second);
        *(BYTE**)(World() + TYPES_OFFSET) = types;
        *(BYTE**)(World() + TYPES_OFFSET + 8) = Type(second ? 2 : 1);
        *(BYTE***)(World() + BUILDINGS_OFFSET) = buildings;
        *(BYTE***)(World() + BUILDINGS_OFFSET + 8) = buildings + 1;
        *(int*)(image + CAMPAIGN_RVA) = -1;
        *(BYTE**)(depot + 0x318) = depot;
        *(BYTE**)(window + 0x240) = depot;
        *(unsigned*)(window + 0x23C) = 5;
        window[0x20] = 1;
        Money() = 1000;
        Spent() = 0;
    }
    PurchaseMsg Buy()
    {
        g_exeBase = image;
        CONTEXT click = {};
        click.R12 = (DWORD64)World();
        click.R13 = (DWORD64)Type(1);
        click.R14 = (DWORD64)window;
        double price = 60;
        memcpy(&click.Xmm12, &price, sizeof(price));
        PurchaseMsg m = {};
        const char* why = "";
        CHECK(Capture(&click, m, &why) == PRESS_TAKE && m.typeIndex == 1);
        return m;
    }
};
static Game buyer, other;

// Round-trip the player hello through a byte stream, with no game or sockets.
static std::vector<BYTE> sent;
static size_t received;
bool NetworkSendExact(NetLink, const void* data, size_t size)
{
    sent.insert(sent.end(), (const BYTE*)data, (const BYTE*)data + size);
    return true;
}

bool NetworkRecvExact(NetLink, void* data, size_t size)
{
    if (received > sent.size() || sent.size() - received < size) return false;
    memcpy(data, sent.data() + received, size);
    received += size;
    return true;
}

static void Connect(Game& host, Game& client)
{
    g_exeBase = host.image;
    CHECK(Purchase_CollectTypeChecks(g_hostTypes));
    std::sort(g_hostTypes.begin(), g_hostTypes.end());
    g_exeBase = client.image;
    LsHello hello = {};
    memcpy(hello.magic, kHelloMagic, sizeof(kHelloMagic));
    std::vector<unsigned> types;
    CHECK(Purchase_CollectTypeChecks(types));
    hello.content.vehicles = (unsigned)types.size();
    sent.clear();
    received = 0;
    CHECK(SendHello(NET_NO_LINK, hello, types));
    LsHello arrived = {};
    CHECK(ReadHello(NET_NO_LINK, arrived, g_playerTypes[0]));
    CHECK(received == sent.size() && arrived.content.vehicles == types.size());
    g_peerSlots = 1;
    g_peers[0].connected = true;
}

static void Run(bool shared)
{
    buyer.Init("bus", "tram");
    if (shared) other.Init("tram", "bus");
    else other.Init("bus", nullptr);
    PurchaseMsg m = buyer.Buy();
    Connect(other, buyer);
    CHECK(LockstepNet_PurchaseAllowed(&m, sizeof(m)) == shared);
    Connect(buyer, other);
    bool order = LockstepNet_PurchaseAllowed(&m, sizeof(m));
    CHECK(order == shared);
    if (order) {
        for (Game* pc : {&buyer, &other}) {
            g_exeBase = pc->image;
            CHECK(Purchase_ApplyCommand(&m, sizeof(m)));
        }
    }
    printf("%s: %.0f / %.0f rubles\n", shared ? "reordered" : "missing", buyer.Money(), other.Money());
    CHECK(buyer.Money() == other.Money() && buyer.Money() == (shared ? 940 : 1000));
    CHECK(buyer.Spent() == other.Spent() && buyer.Spent() == (shared ? 60 : 0));
    CHECK(buyer.Type(1)[0x9C88] == shared && other.Type(0)[0x9C88] == shared);
    CHECK(!buyer.Type(0)[0x9C88] && !other.Type(1)[0x9C88]);
}

int main()
{
    g_routinesOk = 1;
    Run(true);
    Run(false);
    PurchaseMsg m = buyer.Buy();
    CHECK(!LockstepNet_PurchaseAllowed(&m, sizeof(m) - 1));
    g_peers[0].connected = false;
    CHECK(LockstepNet_PurchaseAllowed(&m, sizeof(m)));
    g_peers[0].connected = true;
    g_peerSlots = 2;
    g_playerTypes[1] = g_hostTypes;
    g_peers[1].connected = true;
    CHECK(!LockstepNet_PurchaseAllowed(&m, sizeof(m)));
    LsHello hello = {};
    std::vector<unsigned> ignored;
    received = 0;
    sent.pop_back();
    CHECK(!ReadHello(NET_NO_LINK, hello, ignored));
    received = 0;
    ((LsHello*)(sent.data() + sizeof(LsHeader)))->content.vehicles = 65537;
    CHECK(!ReadHello(NET_NO_LINK, hello, ignored));
    received = 0;
    ((LsHello*)(sent.data() + sizeof(LsHeader)))->content.vehicles = 0;
    CHECK(!ReadHello(NET_NO_LINK, hello, ignored));
    unsigned check = 0;
    CHECK(Purchase_ReadTypeCheck(&m, sizeof(m), check) && check == TypeCheck(buyer.Type(1)));
    CHECK(!Purchase_ReadTypeCheck(&m, sizeof(m) - 1, check) && !check);
    CHECK(!Purchase_ReadTypeCheck(nullptr, sizeof(m), check));
    std::vector<unsigned> checks;
    CHECK(Purchase_CollectTypeChecks(checks) && checks.size() == 2 &&
          checks[0] == TypeCheck(buyer.Type(0)) && checks[1] == TypeCheck(buyer.Type(1)));
    size_t& end = *(size_t*)(buyer.World() + TYPES_OFFSET + 8);
    size_t begin = (size_t)buyer.types;
    for (size_t invalid : {begin - 1, begin + 1, begin + 65537ull * TYPE_STRIDE}) {
        checks.assign(1, 123);
        end = invalid;
        CHECK(!Purchase_CollectTypeChecks(checks) && checks.empty());
    }
    return failures != 0;
}
