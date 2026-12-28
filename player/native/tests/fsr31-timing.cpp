#include "../fsr31-timing.h"
#include <cassert>
#include <cmath>

int main() {
    using namespace fsr31::timing;
    assert(gpuMs(12,1000012,64,1)==1.);
    assert(gpuMs(10,30,0,1)<0 && gpuMs(0,10,65,1)<0 && gpuMs(1,2,32,0)<0);
    // Ignore undefined high bits, including when the hardware clock wraps.
    assert(std::abs(gpuMs(0xfffffff0,0xabc00010,20,50)-0.0016)<1e-9);
    assert(std::abs(gpuMs(UINT64_MAX-9,10,64,100)-0.002)<1e-9);

    Window window;
    Sample s;
    s.frame=100; s.total=43; s.queue=2; s.setup=41;
    s.output="copied"; s.reset="first";
    window.add(s);
    s.frame=102; s.total=1; s.queue=9; s.gap=53;
    s.output="direct"; s.reset="frame-gap";
    window.add(s);
    s.frame=103; s.total=2; s.queue=0; s.gap=15;
    s.output="menu"; s.reset="none";
    window.add(s);
    window.gpu(97,0.5);
    window.gpu(98,8.0);
    window.gpu(99,-1);
    assert(window.count==3 && window.total==46 && window.worst.frame==100);
    assert(window.menus==1 && window.copied==1 && window.resets==2 && window.resetFrame==102);
    assert(window.gapFrame==102 && window.gapPeak==53 && window.queueFrame==102);
    assert(window.gpuCount==2 && window.gpuMisses==1 && window.gpuTotal==8.5);
    assert(window.gpuFrame==98 && window.gpuPeak==8);
    window={};
    assert(!window.count && !window.gpuCount && !window.resets && window.gpuPeak<0);
}
