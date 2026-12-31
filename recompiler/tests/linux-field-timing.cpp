#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <thread>
#include <unistd.h>
#include "runtime.h"
#include "../../player/linux/hdr_linux.h"
#include "../../player/native/tests/mock-lighting.h"

void applyLinuxDisplay();
using Callback=std::function<void(State &)>;
Callback bindUnityMethod(const char *,void *,unsigned,const std::filesystem::path &);

namespace {
float elapsed=1.f/30, physics=1.f/30;
int target=30;
constexpr auto resolution="UnityEngine.Screen::SetResolution";
int width=3440,height=1440,mode=3,changes=0;
void setResolution(int w,int h,int m,int) {
    width=w; height=h; mode=m; ++changes;
}
}

// No live Unity domain or frame-rate statics are present in this test.
Callback wrapLinuxDisplay(const char *,Callback call) { return call; }
void setLinuxSupersample(int) {}
void setLinuxUpscale(unsigned long long) {}
namespace hdr {
void show(bool) {}
void postProcess(Record,void *) {}
}
namespace recomp {
void ReadGuestMemory(void *out,uintptr_t,size_t size) { std::memset(out,0,size); }
void WriteGuestMemory(uintptr_t,const void *,size_t) { assert(false); }
}
extern "C" {
void *il2cpp_class_get_parent(void *) { return nullptr; }
void *il2cpp_class_get_method_from_name(void *,const char *,int) { return nullptr; }
void *il2cpp_runtime_invoke(void *,void *,void **,void **) { return nullptr; }
const char16_t *il2cpp_string_chars(void *name) { return static_cast<const char16_t *>(name); }
int32_t il2cpp_string_length(void *) { return 8; }
void *il2cpp_string_new_utf16(const char16_t *,int32_t) { return nullptr; }
bool il2cpp_gc_is_disabled() { return true; }
bool il2cpp_gc_is_incremental() { return false; }
int64_t il2cpp_gc_get_used_size() { return 0; }
int64_t il2cpp_gc_get_heap_size() { return 0; }
void il2cpp_gc_collect(int) { assert(false); }
}

extern "C" void *il2cpp_resolve_icall(const char *name) {
    const std::string_view key=name;
    if (key==resolution) return reinterpret_cast<void *>(setResolution);
    if (key=="UnityEngine.SceneManagement.SceneManager::GetActiveScene_Injected")
        return reinterpret_cast<void *>(+[](int *handle){*handle=4;});
    if (key=="UnityEngine.SceneManagement.Scene::GetNameInternal")
        return reinterpret_cast<void *>(+[](int)->void *{return const_cast<char16_t *>(u"tw004004");});
    if (key=="UnityEngine.Application::get_targetFrameRate") return reinterpret_cast<void *>(+[]{return target;});
    if (key=="UnityEngine.Application::set_targetFrameRate") return reinterpret_cast<void *>(+[](int hz){target=hz;});
    if (key=="UnityEngine.Time::get_unscaledDeltaTime") return reinterpret_cast<void *>(+[]{return elapsed;});
    if (key=="UnityEngine.Time::get_fixedDeltaTime") return reinterpret_cast<void *>(+[]{return physics;});
    if (key=="UnityEngine.Time::set_fixedDeltaTime") return reinterpret_cast<void *>(+[](float step){physics=step;});
    return lighting_test::resolve(name);
}

int main() {
    char path[]="/tmp/reincomp-field-timing-XXXXXX";
    int fd=mkstemp(path);
    assert(fd>=0);
    close(fd);
    setenv("REINCOMP_DISPLAY_FILE",path,1);
    std::ofstream(path) << "width=3440\nheight=1440\nmode=windowed\nfps=120\nshadow_map=2048\nshadow_strength=115\nshadow_detail=30\n";

    // The game requests mobile fullscreen after the launcher has sized the window.
    auto bindSize=[] { return bindUnityMethod(resolution,il2cpp_resolve_icall(resolution),0,{}); };
    auto gameResize=bindSize();
    State request{};
    request.gpr.x0.qword=1720;
    request.gpr.x1.qword=720;
    request.gpr.x2.qword=1;

    auto walk=[](int frames,int fps) {
        elapsed=1.f/fps;
        float distance=0;
        for (int frame=0;frame<frames;++frame) {
            applyLinuxDisplay();
            distance+=physics;
        }
        return distance;
    };
    // A one-second walk at a steady 120 FPS and another with missed frames.
    assert(std::abs(walk(120,120)-1.f)<0.00001f && target==120);
    assert(lighting_test::atlas==2048);
    gameResize(request);
    assert(changes==0 && width==3440 && height==1440 && mode==3);
    float distance=walk(60,120);
    distance+=walk(30,60);
    assert(std::abs(distance-1.f)<0.00001f);

    std::this_thread::sleep_for(std::chrono::milliseconds(510));
    // A live Display save still reaches Unity through the native resolver.
    std::ofstream(path) << "width=1920\nheight=1080\nmode=borderless\nfps=30\n";
    assert(std::abs(walk(30,30)-1.f)<0.00001f && target==30 && physics==1.f/30);
    assert(lighting_test::atlas==1024);
    gameResize(request);
    assert(changes==1 && width==1920 && height==1080 && mode==1);
    std::remove(path);

    // Without launcher-managed Display settings, the ordinary bridge still works.
    unsetenv("REINCOMP_DISPLAY_FILE");
    bindSize()(request);
    assert(changes==2 && width==1720 && height==720 && mode==1);
    setenv("REINCOMP_DISPLAY_FILE","",1);
    bindSize()(request);
    assert(changes==3);
    std::puts("PASS Linux Display keeps the launch size and applies live resolution changes");
}
