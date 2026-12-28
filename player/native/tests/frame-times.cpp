// Compile with MinGW: g++ -std=c++17 frame-times.cpp -o frame-times.exe
#include "../frame-times.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static std::string read(const char *path) {
    std::ifstream in(path);
    std::stringstream text;
    text<<in.rdbuf();
    return text.str();
}

static int count(const std::string &text,const char *word) {
    int n=0;
    for (size_t at=text.find(word); at!=std::string::npos; at=text.find(word,at+1)) ++n;
    return n;
}

int main() {
    using namespace frame_times;
    // 60 FPS: one missed frame (33 ms) is late, a slow 24 ms one is not.
    assert(late(33.4,expected(60)) && !late(24,expected(60)));
    // 165 FPS still needs 25 ms before a frame counts as a drop.
    assert(!late(20,expected(165)) && late(26,expected(165)));
    // "As fast as it can" is judged against 60 FPS.
    assert(expected(0)==expected(60) && expected(-1)==expected(60));

    const char *path="frame-times-test.log", *previous="frame-times-test.prev.log";
    DeleteFileA(path); DeleteFileA(previous);
    {
        Log log(path,previous);
        log.enterScene(7,L"dark_gameplay",13);
        double now=0;
        for (int id=1; id<=120; ++id) {         // two seconds at 60 FPS, one 80 ms hitch
            const double ms=id==70 ? 80 : 1000.0/60;
            now+=ms;
            log.frame(id,ms,now,60);
        }
    }
    auto text=read(path);
    assert(count(text,"scene ")==1 && text.find("scene=7 dark_gameplay")!=std::string::npos);
    assert(count(text,"drop ")==1 && text.find("frame=70 ms=80.0 expected=16.7")!=std::string::npos);
    assert(count(text,"second ")==2 && text.find("worst=80.0 late=1")!=std::string::npos);
    // A new run keeps the last one beside it.
    { Log again(path,previous); }
    assert(read(previous)==text && read(path).empty());
    {
        Log log(path,previous);
        log.enterScene(4,L"battle",6);
        stages={};
        stages.id=41;
        stages.start=100;
        stages.cycles=500;
        stages.rendered(110,116);
        stages.rendered(117,124);
        stages.scan=8;
        stages.limit=1;
        // Unity skipped an input callback. The render ID is the actual
        // starting frame, which can differ from the closing frame minus one.
        log.frame(43,33.1,33.1,60,133.1,3500500);
        stages={};
        stages.id=43;
        stages.start=133.1;
        log.frame(44,700,733.1,60,833.1,0,true);
        log.enterScene(7,L"map",3);
        for(int i=0;i<31;++i)log.frame(i+45,1000./30,733.1+(i+1)*1000./30,30);
    }
    text=read(path);
    assert(count(text,"over33 ")==1 && !count(text,"drop "));
    assert(text.find("startFrame=41 startQpcMs=100.000 endQpcMs=133.100")!=std::string::npos);
    assert(text.find("renderCalls=2 renderMs=13.000 scanMs=8.000 limiterMs=1.000 mainMcycles=3.50")!=std::string::npos);
    assert(text.find("beforeRenderMs=10.000 afterRenderMs=9.100")!=std::string::npos);
    assert(count(text,"transition ")==1 && count(text,"beforeRenderMs=")==1);
    assert(text.find("fps=30.0 worst=33.3 late=0")!=std::string::npos);
    DeleteFileA(path); DeleteFileA(previous);
    return 0;
}
