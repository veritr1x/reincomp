#pragma once
// How much memory Linux still has for the game, in bytes (/proc/meminfo).
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace memory_room {
struct Room { uint64_t total=0,available=0; };
inline Room parse(const char *text) {
    const auto find=[&](const char *name) -> uint64_t {
        const char *at=std::strstr(text,name);
        unsigned long long kib=0;
        return at && std::sscanf(at+std::strlen(name)," %llu kB",&kib)==1 ? kib*1024 : 0;
    };
    return {find("MemTotal:"),find("MemAvailable:")};
}
inline Room read() {
    char text[4096];
    size_t n=0;
    if (auto file=std::fopen("/proc/meminfo","re")) {
        n=std::fread(text,1,sizeof(text)-1,file);
        std::fclose(file);
    }
    text[n]=0;
    return parse(text);
}
}
