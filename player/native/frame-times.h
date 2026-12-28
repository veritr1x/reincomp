// A running record of frame times, for finding frame and FPS drops after the
// fact. frame-state.log keeps its 5-second summaries (tests read them); this
// log adds a line each second and a line for every frame that took too long,
// each stamped with the wall clock so "it stuttered at 9:41" can be matched.
// The last run is kept beside it as frame-times.prev.log.
//
//   scene   <utc> scene=<id> <name>
//   second  <utc> scene=<id> fps=<n> worst=<ms> late=<n>
//   drop    <utc> scene=<id> frame=<n> ms=<interval> expected=<ms>
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <windows.h>

namespace frame_times {

inline double qpcMs(){
    static const double scale=[] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000./f.QuadPart; }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return t.QuadPart*scale;
}

// The interval ending at input N contains the render callback for N-1.
// Retain the actual starting ID because Unity can skip callbacks. These
// timestamps bracket CPU calls, including driver waits, not GPU execution.
struct Stages {
    int id=-1;
    double start=0,first=0,last=0,render=0,scan=0,scanStart=0,limit=0;
    unsigned cameras=0;
    ULONG64 cycles=0;
    void rendered(double begin,double end){
        if(!cameras++)first=begin;
        last=end;
        render+=end-begin;
    }
    void write(FILE *file,double end,ULONG64 current) const {
        if(id<0)return;
        std::fprintf(file," startFrame=%d startQpcMs=%.3f endQpcMs=%.3f renderCalls=%u renderMs=%.3f"
            " scanMs=%.3f limiterMs=%.3f mainMcycles=%.2f",id,start,end,cameras,render,scan,limit,
            cycles && current>=cycles ? double(current-cycles)/1e6 : -1.);
        if(cameras)std::fprintf(file," beforeRenderMs=%.3f afterRenderMs=%.3f",first-start,end-last);
    }
};
inline thread_local Stages stages;

// A frame is late when it takes more than twice its expected time and at
// least 25 ms (40 FPS): a 60 FPS game that misses one frame shows 33 ms.
inline bool late(double ms,double expected){
    return ms>std::max(2*expected,25.0);
}

// Expected frame time for the game's target rate; the game's 0 or -1 means
// "as fast as it can", for which 60 FPS is the yardstick.
inline double expected(int targetFps){
    return 1000.0/(targetFps>0 ? std::min(targetFps,1000) : 60);
}

struct Second {
    double start=-1, worst=0;
    unsigned frames=0, late=0,over33=0;
    int worstFrame=-1;
    // Adds a frame ending at now (ms); true once a whole second is counted.
    bool add(double now,double ms,bool wasLate,int id=-1){
        if(start<0)start=now-ms;
        if(ms>worst)worstFrame=id;
        ++frames; worst=std::max(worst,ms); late+=wasLate; over33+=ms>33;
        return now-start>=1000.0;
    }
    double fps(double now) const { return now>start ? 1000.0*frames/(now-start) : 0; }
    void reset(double now){ *this={}; start=now; }
};

// A log past this size stops growing; a long session keeps its first hours.
constexpr long kLimit=32l<<20;

class Log {
    FILE *file=nullptr;
    Second second;
    int scene=0;
    static void stamp(char (&out)[32]){
        SYSTEMTIME t; GetSystemTime(&t);
        std::snprintf(out,sizeof out,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
            t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    }
    bool room(){
        if(file && std::ftell(file)>kLimit){std::fclose(file);file=nullptr;}
        return file!=nullptr;
    }
public:
    explicit Log(const char *path="frame-times.log",const char *previous="frame-times.prev.log"){
        MoveFileExA(path,previous,MOVEFILE_REPLACE_EXISTING);
        file=std::fopen(path,"w");
    }
    ~Log(){ if(file)std::fclose(file); }
    Log(const Log &)=delete;
    Log &operator=(const Log &)=delete;
    // A scene change; the frame across it is not counted (loading is not a drop).
    void enterScene(int id,const wchar_t *name,int size){
        scene=id;
        second={};
        if(!room())return;
        char at[32]; stamp(at);
        std::fprintf(file,"scene %s scene=%d %.*ls\n",at,id,size,name?name:L"");
        std::fflush(file);
    }
    // One finished frame: its interval and the clock now, in ms.
    void frame(int id,double ms,double now,int targetFps,double end=0,ULONG64 cycles=0,bool crossing=false){
        const double want=expected(targetFps);
        const bool slow=late(ms,want);
        if(!room())return;
        // Record the exact 33 ms boundary separately from the existing
        // missed-frame rule. Avoid logging every frame of a 30 Hz cap.
        if(crossing || slow || (want<33 && ms>33)){
            char at[32]; stamp(at);
            std::fprintf(file,"%s %s scene=%d frame=%d ms=%.1f expected=%.1f",
                crossing?"transition":slow?"drop":"over33",at,scene,id,ms,want);
            stages.write(file,end,cycles);
            std::fputc('\n',file);
        }
        if(crossing)return; // Keep scene changes out of the FPS statistics.
        if(second.add(now,ms,slow,stages.id)){
            char at[32]; stamp(at);
            std::fprintf(file,"second %s scene=%d fps=%.1f worst=%.1f late=%u over33=%u worstStartFrame=%d targetFps=%d\n",
                at,scene,second.fps(now),second.worst,second.late,second.over33,second.worstFrame,targetFps);
            std::fflush(file);
            second.reset(now);
        }
    }
};

}
