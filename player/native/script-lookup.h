#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

// Unity looks up the MonoScript for a class every time AddComponent runs.
// Keep only integer instance IDs and positions. Never extend a script's
// lifetime or dereference an object saved by a previous call.
namespace script_lookup {
using Id = int32_t;
struct List { const Id *first, *last; };
struct Hint {
    uintptr_t type = 0;
    size_t index = 0;
    Id id = 0;
};

struct Cache {
    std::array<Hint, 1024> hints{};

    template<class Resolve, class Matches, class Search, class Instance>
    void *find(const List *list, uintptr_t type, Resolve resolve, Matches matches,
               Search search, Instance instance, bool &hit) {
        hit = false;
        if (!type || !list->first || list->first >= list->last) return search();
        auto &hint = hints[((type >> 5) ^ (type >> 15)) % hints.size()];
        if (hint.type == type && hint.index < size_t(list->last-list->first)
            && list->first[hint.index] == hint.id) {
            const Id id = hint.id;
            if (auto *script = resolve(&id); script && matches(script, type)) {
                hit = true;
                return script;
            }
        }
        // Preserve Unity's ordering and lazy loading on misses. Re-read
        // the range after searching, since loading can relocate the list.
        void *script = search();
        hint = {};
        if (script && list->first && list->last > list->first) {
            const Id id = instance(script);
            const auto pos = std::find(list->first, list->last, id);
            if (id && pos != list->last) hint = {type, size_t(pos-list->first), id};
        }
        return script;
    }
};
}
