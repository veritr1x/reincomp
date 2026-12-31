// g++ -std=c++17 -O2 script-lookup.cpp -o script-lookup
#include "../script-lookup.h"
#include <cassert>
#include <cstdio>

using namespace script_lookup;

int main() {
    struct Script { Id id; uintptr_t type; };
    Script a{1, 0x100}, b{2, 0x200}, moved{1, 0x100};
    Id ids[]{1, 2}, replacement[]{2, 1};
    List list{ids, ids+2};
    Script *live[]{nullptr, &a, &b};
    int scans = 0;
    Cache cache;
    auto query = [&](uintptr_t type, bool expectedHit, Script *expected) {
        bool hit = !expectedHit;
        const int before = scans;
        auto resolve = [&](const Id *id) { return live[*id]; };
        auto matches = [](void *p, uintptr_t t) { return static_cast<Script *>(p)->type == t; };
        auto scan = [&]() -> void * {
            ++scans;
            for (auto id = list.first; id != list.last; ++id)
                if (auto p = resolve(id); p && matches(p, type)) return p;
            return nullptr;
        };
        void *result = cache.find(&list, type, resolve, matches, scan,
                                  [](void *p) { return static_cast<Script *>(p)->id; }, hit);
        assert(result == expected && hit == expectedHit && scans == before + !hit);
    };
    query(a.type, false, &a);
    query(a.type, true, &a);
    live[1] = &moved; // An ID can now resolve to a different address.
    query(a.type, true, &moved);
    list = {replacement, replacement+2};
    query(a.type, false, &moved);
    query(a.type, true, &moved);
    list.last--;
    query(a.type, false, nullptr);
    list.last++;
    query(a.type, false, &moved);
    moved.type = 0x300; // Same slot and ID, different class.
    query(a.type, false, nullptr);
    moved.type = a.type + 1; // Same hash bucket.
    b.type = a.type;
    query(b.type, false, &b);
    query(moved.type, false, &moved);
    query(b.type, false, &b);
    query(b.type, true, &b);
    live[2] = nullptr;
    query(b.type, false, nullptr);
    query(b.type, false, nullptr);
    live[2] = &b;
    query(b.type, false, &b);
    query(0, false, nullptr);
    list = {};
    query(b.type, false, nullptr);
    std::puts("Script lookup checks passed.");
}
