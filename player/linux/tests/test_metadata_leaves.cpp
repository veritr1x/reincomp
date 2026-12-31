// The IL2CPP metadata getters the Linux player reads itself (metadata_leaves.h),
// without the game. Field recognition is tested in test_metadata_accessors.py.
//   tests/run.sh BUNKER    (Linux)
#include "../metadata_leaves.h"
#include "../../native/class-hierarchy.h"
#include <cstdio>

namespace {
int failures=0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); ++failures; } } while (0)
}

int main() {
    // Reading: the loaded width only, zero-extended; an ADD returns the address.
    struct alignas(8) Object { uint8_t bytes[96]; } object{};
    for (int i=0;i<96;++i) object.bytes[i]=uint8_t(0xA0+i);
    const auto base=reinterpret_cast<uintptr_t>(&object);
    CHECK(metadata_leaves::read<1>(base,74)==object.bytes[74]);
    uint16_t expected2; std::memcpy(&expected2,object.bytes+7,2);
    CHECK(metadata_leaves::read<2>(base,7)==expected2);
    uint32_t expected4; std::memcpy(&expected4,object.bytes+24,4);
    CHECK(metadata_leaves::read<4>(base,24)==expected4);
    uint64_t expected8; std::memcpy(&expected8,object.bytes,8);
    CHECK(metadata_leaves::read<8>(base,0)==expected8);
    CHECK(metadata_leaves::read<0>(base,20)==base+20);

    // The subclass cache: one original call per pair, the cached answer after.
    using class_hierarchy::Query;
    class_hierarchy::Cache cache;
    int calls=0;
    int a=0,b=0,c=0;
    auto yes=[&]{ ++calls; return true; };
    auto no=[&]{ ++calls; return false; };
    CHECK(cache.check(&a,&b,Query::Subclass,yes) && calls==1);
    CHECK(cache.check(&a,&b,Query::Subclass,no) && calls==1);
    CHECK(!cache.check(&a,&b,Query::SubclassOrInterface,no) && calls==2);
    CHECK(!cache.check(&a,&c,Query::Subclass,no) && calls==3);
    CHECK(!cache.check(nullptr,&c,Query::Subclass,no) && calls==4);
    cache.clear();
    CHECK(!cache.check(&a,&b,Query::Subclass,no) && calls==5);
    // A type is its own parent in HasParent, never its own subclass.
    CHECK(!cache.check(&a,&a,Query::Subclass,no) && calls==6);
    CHECK(cache.check(&a,&a,Query::HasParent,yes) && calls==7);
    CHECK(!cache.check(&a,&a,Query::Subclass,yes) && calls==7);
    CHECK(cache.check(&a,&a,Query::HasParent,no) && calls==7);
    CHECK(!cache.check(&a,nullptr,Query::HasParent,no) && calls==8);
    CHECK(cache.check(&a,nullptr,Query::HasParent,yes) && calls==9);
    // Two distinct classes hashing to the same slot cannot share an answer.
    alignas(8192) unsigned char types[8192]{};
    CHECK(cache.check(types,&a,Query::HasParent,yes) && calls==10);
    CHECK(!cache.check(types+4104,&a,Query::HasParent,no) && calls==11);
    CHECK(cache.check(types,&a,Query::HasParent,yes) && calls==12);

    if (failures) { std::fprintf(stderr,"%d failure(s)\n",failures); return 1; }
    std::puts("PASS metadata leaves: single-load getters read the selected field; subclass checks are cached");
    return 0;
}
