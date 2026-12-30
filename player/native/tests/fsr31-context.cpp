// Windows integration test for the OpenGL context switch when applying
// V-Sync. Link fsr31-pass.cpp, fsr31-interop.cpp and fsr31.cpp as for
// Fsr31.dll. REINCOMP_INSTALL_ROOT must contain game/ with the FSR runtime.
#include "../fsr31-pass.h"
#include "../fsr31-live.h"
#include "../gpu-choice.h"
#include <GL/gl.h>
#include <GL/glext.h>
#include <cassert>
#include <cmath>
#include <cstdarg>

namespace fsr31 {
void status(const char *format, ...) {
    va_list args;
    va_start(args,format);
    std::vfprintf(stderr,format,args);
    va_end(args);
    std::fputc('\n',stderr);
}
void running(const std::string &) {}
void disable(const char *reason) {
    status("Unexpected failure: %s",reason);
    std::abort();
}
}

int main() {
    using namespace fsr31;
    if (!std::getenv("REINCOMP_INSTALL_ROOT")) return 77;
    _wputenv_s(L"REINCOMP_PLAYER_DATA",L""); // leave the player's startup marker alone
    DWORD nvidia=1,amd=1;
    if (auto id=std::getenv("REINCOMP_GPU")) assert(gpu_choice::install(id,nvidia,amd));
    auto window=CreateWindowW(L"STATIC",L"FSR test",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    if (!window) return 77;
    auto dc=GetDC(window);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize=sizeof pfd;
    pfd.nVersion=1;
    pfd.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;
    pfd.cColorBits=32;
    assert(SetPixelFormat(dc,ChoosePixelFormat(dc,&pfd),&pfd));
    auto first=wglCreateContext(dc),second=wglCreateContext(dc);
    assert(first && second && wglShareLists(first,second));
    assert(wglMakeCurrent(dc,first));
    if (!wglGetProcAddress("glGetTextureSubImage")) return 77;
    auto clear=reinterpret_cast<PFNGLCLEARTEXIMAGEPROC>(wglGetProcAddress("glClearTexImage"));
    auto read=reinterpret_cast<PFNGLGETTEXTURESUBIMAGEPROC>(wglGetProcAddress("glGetTextureSubImage"));
    auto framebuffers=reinterpret_cast<PFNGLCREATEFRAMEBUFFERSPROC>(wglGetProcAddress("glCreateFramebuffers"));
    auto arrays=reinterpret_cast<PFNGLCREATEVERTEXARRAYSPROC>(wglGetProcAddress("glCreateVertexArrays"));
    auto isFramebuffer=reinterpret_cast<PFNGLISFRAMEBUFFERPROC>(wglGetProcAddress("glIsFramebuffer"));
    auto isArray=reinterpret_cast<PFNGLISVERTEXARRAYPROC>(wglGetProcAddress("glIsVertexArray"));
    auto texture=[](int w,int h,bool depth=false) {
        GLuint id{};
        glGenTextures(1,&id);
        glBindTexture(GL_TEXTURE_2D,id);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D,0,depth?GL_R32F:GL_RGBA16F,w,h,0,depth?GL_RED:GL_RGBA,GL_FLOAT,nullptr);
        return id;
    };
    SceneFrame f{};
    f.generation=1;
    f.camera=1;
    f.choice=live::Fsr3;
    f.nearClip=.1f; f.farClip=100.f; f.verticalFov=1.f;
    f.clipFromWorld=motion::camera(motion::identity,motion::identity);
    f.renderWidth=192; f.renderHeight=108; f.width=384; f.height=216;
    f.sceneColor=texture(f.renderWidth,f.renderHeight);
    f.sceneDepth=texture(f.renderWidth,f.renderHeight,true);
    f.destination=texture(f.width,f.height);
    const float depth=.5f;
    clear(f.sceneDepth,0,GL_RED,GL_FLOAT,&depth);
    auto draw=[&](bool direct,float red) {
        ++f.index;
        f.copyOutput=!direct;
        f.directOutput=direct?sharedOutput(f.generation):0;
        const GLuint result=direct?f.directOutput:f.destination;
        assert(result);
        const float color[]={red,.5f,.75f,1.f};
        clear(f.sceneColor,0,GL_RGBA,GL_FLOAT,color);
        f.queued=std::chrono::steady_clock::now();
        renderEvent(Composite,new SceneFrame(f));
        float pixel[4]{};
        read(result,0,f.width/2,f.height/2,0,1,1,1,GL_RGBA,GL_FLOAT,sizeof pixel,pixel);
        assert(glGetError()==GL_NO_ERROR);
        for(int i=0;i<3;++i)assert(std::abs(pixel[i]-color[i])<.07f);
    };
    draw(false,.25f);
    assert(!contextLost(f.generation));
    for(auto context:{second,first}) {
        assert(wglMakeCurrent(dc,context));
        // Unity can already own the old numeric names in this context.
        GLuint fb[8]{},vao[8]{};
        framebuffers(8,fb);
        arrays(8,vao);
        // Commands already queued need both forms of the old final blit.
        draw(true,.75f);
        draw(false,.5f);
        assert(contextLost(f.generation));
        ++f.generation; // camera retires the old wrapper at the same size
        assert(!contextLost(f.generation) && !sharedOutput(f.generation));
        draw(false,.25f);
        draw(true,.25f);
        assert(!contextLost(f.generation));
        for(auto name:fb)assert(isFramebuffer(name));
        for(auto name:vao)assert(isArray(name));
    }
    releasePass(0);
    assert(!sharedOutput(f.generation));
    const GLuint names[]={f.sceneColor,f.sceneDepth,f.destination};
    glDeleteTextures(3,names);
    assert(glGetError()==GL_NO_ERROR);
    wglMakeCurrent(nullptr,nullptr);
    wglDeleteContext(second);
    wglDeleteContext(first);
    ReleaseDC(window,dc);
    DestroyWindow(window);
}
