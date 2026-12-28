// Compile with MinGW: g++ -std=c++17 borderless-window.cpp -lgdi32 -o borderless-window.exe
#include "../window-size.h"
#include <cassert>

int main() {
    const auto originalDesktop=GetThreadDesktop(GetCurrentThreadId());
    const auto name=L"ReincompWindowTest"+std::to_wstring(GetCurrentProcessId());
    HDESK desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    assert(desktop && SetThreadDesktop(desktop));
    HWND window=CreateWindowExW(0,L"STATIC",L"Borderless window test",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        50,50,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    assert(window);
    RECT before{};
    assert(GetWindowRect(window,&before));
    const auto original=GetWindowLongPtrW(window,GWL_STYLE);
    MONITORINFO monitor{sizeof(monitor)};
    assert(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor));

    using window_size::Mode;
    using window_size::RenderSize;
    RenderSize render{RenderSize::pack(1280,720)};
    assert(!render.request(Mode::Borderless,0,0));
    assert(render.request(Mode::Borderless,2558,1438)==(RenderSize::scaled|RenderSize::pack(1280,720)));
    assert(render.request(Mode::Borderless,3838,2158)==render.request(Mode::Borderless,2558,1438));
    assert(render.request(Mode::Windowed,1024,600)==RenderSize::pack(1024,600));
    assert(render.request(Mode::Exclusive,1920,1080)==RenderSize::pack(1920,1080));
    render.selected=RenderSize::pack(2560,1440);
    assert(render.request(Mode::Borderless,3838,2158)==(RenderSize::scaled|RenderSize::pack(2560,1440)));
    assert(!RenderSize::pack(-1,720) && !RenderSize::pack(1280,65536));
    window_size::Fullscreen fullscreen;
    assert(fullscreen.set(window,Mode::Borderless));
    assert(fullscreen.set(window,Mode::Borderless));
    RECT bounds{},client{};
    assert(GetWindowRect(window,&bounds) && EqualRect(&bounds,&monitor.rcMonitor));
    const auto style=GetWindowLongPtrW(window,GWL_STYLE);
    assert((style&(WS_POPUP|WS_CAPTION|WS_THICKFRAME))==WS_BORDER);
    assert(!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST));
    // A monitor-sized OpenGL client can bypass the desktop compositor.
    assert(GetClientRect(window,&client));
    assert(client.right<bounds.right-bounds.left && client.bottom<bounds.bottom-bounds.top);
    // The frame is black, not the system's light frame color.
    assert(fullscreen.paintFrame(window));
    const HDC frame=GetWindowDC(window);
    assert(GetPixel(frame,0,0)==RGB(0,0,0) && GetPixel(frame,bounds.right-bounds.left-1,client.bottom/2)==RGB(0,0,0));
    ReleaseDC(window,frame);
    WINDOWPOS lateResize{window,nullptr,bounds.left-1,bounds.top-1,client.right+4,client.bottom+4,0};
    fullscreen.constrain(window,lateResize);
    assert(lateResize.x==bounds.left && lateResize.y==bounds.top &&
           lateResize.cx==bounds.right-bounds.left && lateResize.cy==bounds.bottom-bounds.top);

    // Selecting exclusive while viewing Bunker keeps the menu composed.
    fullscreen.covered=true;
    assert(fullscreen.set(window,Mode::Exclusive));
    assert(fullscreen.mode==Mode::Exclusive && fullscreen.presented==Mode::Borderless);
    assert(fullscreen.toggle()==Mode::Windowed);
    assert(fullscreen.set(window,Mode::Windowed));
    assert(GetWindowRect(window,&bounds) && EqualRect(&bounds,&before));
    assert(GetWindowLongPtrW(window,GWL_STYLE)==original);
    DestroyWindow(window);
    assert(SetThreadDesktop(originalDesktop));
    CloseDesktop(desktop);
}
