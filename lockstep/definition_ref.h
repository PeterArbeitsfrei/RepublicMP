// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "host.h"
#include <string>
#include <unordered_map>
#include <vector>

// One instance per command. Resource indices are shared, but Workshop
// vehicle types can be installed in a different order on each computer.
class DefinitionRefs {
    using Address = unsigned __int64;
    static constexpr unsigned typeStride = 0x9F08, resourceStride = 0x340;
    static constexpr unsigned maxTypes = 65536;
    Address world;
    std::unordered_map<std::string, Address> byName;
    std::unordered_map<Address, unsigned> written;
    std::vector<Address> received;

    static bool CopyBytes(void* out, Address p, size_t n)
    {
        __try {
            memcpy(out, (const void*)p, n);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool Table(unsigned offset, unsigned stride, Address (&v)[2])
    {
        return CopyBytes(v, world + offset, sizeof(v)) && v[0] && v[1] >= v[0] && (v[1] - v[0]) % stride == 0;
    }

    bool LoadTypes()
    {
        if (!byName.empty()) return true;
        Address v[2];
        if (!Table(0x12840, typeStride, v) || (v[1] - v[0]) / typeStride > maxTypes) return false;
        for (Address p = v[0]; p < v[1]; p += typeStride) {
            char name[64];
            if (!CopyBytes(name, p + 0x200, sizeof(name))) {
                byName.clear();
                return false;
            }
            if (!name[0] || !memchr(name, 0, sizeof(name))) continue;
            auto entry = byName.emplace(name, p);
            if (!entry.second) entry.first->second = 0; // ambiguous even if one index matches
        }
        return true;
    }

public:
    explicit DefinitionRefs(Address world) : world(world) {}

    Address TypeAt(const char (&name)[64])
    {
        if (!name[0] || !memchr(name, 0, sizeof(name)) || !LoadTypes()) return 0;
        auto it = byName.find(name);
        return it == byName.end() ? 0 : it->second;
    }

    bool TypeName(Address p, char (&name)[64])
    {
        Address v[2];
        char text[64];
        if (!Table(0x12840, typeStride, v) || p < v[0] || p >= v[1] || (p - v[0]) % typeStride ||
            !CopyBytes(text, p + 0x200, sizeof(text)) || TypeAt(text) != p) return false;
        memset(name, 0, sizeof(name));
        memcpy(name, text, strlen(text));
        return true;
    }

    bool ResourceIndex(Address p, unsigned& index)
    {
        Address v[2];
        if (!Table(0xC2B0, resourceStride, v) || p < v[0] || p >= v[1] || (p - v[0]) % resourceStride) return false;
        index = (unsigned)((p - v[0]) / resourceStride);
        return true;
    }

    Address ResourceAt(unsigned index)
    {
        Address v[2];
        if (!Table(0xC2B0, resourceStride, v) || index >= (v[1] - v[0]) / resourceStride) return 0;
        return v[0] + (Address)index * resourceStride;
    }

    // Tags 0 and 1 retain their layout. Tag 2 (a peer's model index) is
    // retired. Tag 3 carries a command-local number and, on its first use,
    // the complete name. Repeated references stay at five bytes per row.
    template <class Writer> bool Write(Writer& w, Address p)
    {
        if (!p) {
            w.u8(0);
            w.u32(0);
            return true;
        }
        unsigned index;
        if (ResourceIndex(p, index)) {
            w.u8(1);
            w.u32(index);
            return true;
        }
        auto entry = written.emplace(p, (unsigned)written.size());
        w.u8(3);
        w.u32(entry.first->second);
        if (entry.second) {
            char name[64];
            if (!TypeName(p, name)) return false;
            BYTE n = (BYTE)strlen(name);
            w.u8(n);
            w.raw(name, n);
        }
        return true;
    }

    template <class Reader> bool Read(Reader& in, Address& p)
    {
        BYTE tag = in.u8();
        unsigned index = in.u32();
        p = 0;
        if (!in.ok) return false;
        if (tag == 0) return index == 0;
        if (tag == 1) {
            p = ResourceAt(index);
            return p != 0;
        }
        if (tag != 3 || index > received.size() || index >= maxTypes) return false;
        if (index == received.size()) {
            char name[64] = {};
            BYTE n = in.u8();
            if (!n || n >= sizeof(name) || !in.raw(name, n) || memchr(name, 0, n)) return false;
            Address type = TypeAt(name);
            if (!type) return false;
            received.push_back(type);
        }
        p = received[index];
        return true;
    }
};
