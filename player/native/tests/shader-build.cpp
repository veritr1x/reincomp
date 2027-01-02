// shader-build.h with a made-up OpenGL driver, for test_shader_build.py:
//   shader-build LIBRARY CALLS [MISSING [draw | store | battle | cached | skip | source]]
// It writes each program that reaches the driver to CALLS and lacks the
// function MISSING. A vertex shader with "refuse" does not link, and one with
// "slow" takes 20 ms. "draw" first draws every program as prepareBinaries
// (shader-build-windows.h) does the battle programs, and "store" keeps the
// programs itself, where every fifth one already is. "battle" warms the
// first four, "cached" already has them all, "skip" takes longer to draw.
// "source" is a card that loads saved programs slowly.
#include "../shader-build.h"
#include <cassert>
#include <map>

namespace {
struct Program {
    std::vector<GLuint> shaders;
    std::map<GLuint, std::string> attributes;
    bool hint = false, linked = false, depthOnly = false;
    int asked = 0;
};
std::FILE *calls;
std::map<GLuint, std::string> shaders;
std::map<GLuint, Program> programs;
GLuint last = 0;
bool slowDraw = false;

GLuint APIENTRY createShader(GLenum type) { shaders[++last] = type == GL_VERTEX_SHADER ? "V:" : "F:"; return last; }
void APIENTRY shaderSource(GLuint id, GLsizei count, const GLchar *const *texts, const GLint *lengths) {
    for (GLsizei i = 0; i < count; ++i) shaders.at(id).append(texts[i], lengths[i]);
}
void APIENTRY compileShader(GLuint id) { shaders.at(id) += ' '; }
void APIENTRY deleteShader(GLuint id) { shaders.erase(id); }
GLuint APIENTRY createProgram() { programs[++last]; return last; }
void APIENTRY attachShader(GLuint id, GLuint shader) { programs.at(id).shaders.push_back(shader); }
void APIENTRY bindAttribLocation(GLuint id, GLuint place, const GLchar *name) { programs.at(id).attributes[place] = name; }
void APIENTRY programParameteri(GLuint id, GLenum name, GLint value) {
    programs.at(id).hint = name == GL_PROGRAM_BINARY_RETRIEVABLE_HINT && value == GL_TRUE;
}
void APIENTRY linkProgram(GLuint id) {
    Program &program = programs.at(id);
    std::string line;
    for (GLuint shader : program.shaders) line += shaders.at(shader);
    if (line.find("slow") != std::string::npos) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    program.linked = line.find("refuse") == std::string::npos;
    program.depthOnly = line.find("F:SV_TARGET0") != std::string::npos;
    for (const auto &[place, name] : program.attributes) line += std::to_string(place) + "=" + name + " ";
    std::fprintf(calls, "%s%s waiting=%zu\n", line.c_str(), program.hint ? "hint" : "no hint", programs.size());
}
void APIENTRY getProgramiv(GLuint id, GLenum what, GLint *value) {
    Program &program = programs.at(id);
    if (what == GL_ACTIVE_UNIFORMS) { *value = 3; return; }
    *value = what == GL_LINK_STATUS ? program.linked : ++program.asked > 2;
}
void APIENTRY deleteProgram(GLuint id) {
    if (programs.at(id).linked && programs.at(id).asked <= 2) std::fputs("deleted before it was done\n", calls);
    programs.erase(id);
}
const GLubyte *APIENTRY getString(GLenum what) {
    return reinterpret_cast<const GLubyte *>(what == GL_VENDOR ? "Vendor" : what == GL_RENDERER ? "Card" : what == GL_VERSION ? "4.5" : nullptr);
}
void APIENTRY finish() { std::fprintf(calls, "finish, %zu left\n", programs.size()); }
void APIENTRY maxThreads(GLuint count) { std::fprintf(calls, "threads %x\n", count); }

GLuint current, bindings;
GLint units[2];
void APIENTRY integer(GLenum what, GLint *value) { *value = what == GL_MAX_UNIFORM_BLOCK_SIZE ? 1024 : 4; }
void APIENTRY generate(GLsizei n, GLuint *out) { assert(n == 1); *out = 1; }
void APIENTRY bindArray(GLuint id) { assert(id == 1); }
void APIENTRY bindBuffer(GLenum target, GLuint id) {
    assert((target == GL_UNIFORM_BUFFER || target == GL_ARRAY_BUFFER) && id == 1);
}
void APIENTRY bufferData(GLenum target, GLsizeiptr size, const void *data, GLenum) {
    assert(target == GL_UNIFORM_BUFFER && size == 1024);
    for (int i = 0; i < size; ++i) assert(static_cast<const char *>(data)[i] == 0);
}
void APIENTRY bindBase(GLenum target, GLuint index, GLuint id) {
    assert(target == GL_UNIFORM_BUFFER && id == 1 && index == bindings);
    ++bindings;
}
void APIENTRY use(GLuint id) {
    if (id) {
        assert(programs.at(id).linked && programs.at(id).asked > 2);
        units[0] = units[1] = 0;
    }
    current = id;
}
void APIENTRY uniform(GLuint id, GLuint index, GLsizei, GLsizei *, GLint *size, GLenum *type, GLchar *name) {
    assert(id == current && index < 3);
    *type = index == 0 ? GL_SAMPLER_2D : index == 1 ? GL_SAMPLER_CUBE : GL_FLOAT;
    *size = 1;
    std::strcpy(name, index == 0 ? "texture" : index == 1 ? "cube" : "value");
}
GLint APIENTRY location(GLuint id, const GLchar *name) {
    assert(id == current && std::strcmp(name, "value"));
    return std::strcmp(name, "cube") == 0;
}
void APIENTRY set(GLint index, GLint value) { units[index] = value; }
GLenum formats[4], output;
GLuint frame, targets;
bool attached[5][4], blend, alpha;
unsigned attributes;
GLsizei strides[8];
GLenum types[8];
void APIENTRY renderbuffers(GLsizei n, GLuint *out) { assert(n == 3); out[0] = 1; out[1] = 2; out[2] = 3; }
void APIENTRY framebuffers(GLsizei n, GLuint *out) { assert(n == 1); *out = ++targets; }
GLint APIENTRY outputLocation(GLuint id, const char *name) {
    assert(id == current && !std::strcmp(name, "SV_TARGET0"));
    return programs.at(id).depthOnly ? 0 : -1;
}
void APIENTRY storage(GLuint id, GLenum format, GLsizei w, GLsizei h) {
    assert(id <= 3 && w == 16 && h == 16);
    formats[id] = format;
}
void APIENTRY attach(GLuint id, GLenum point, GLenum type, GLuint buffer) {
    assert(id && id <= 4 && type == GL_RENDERBUFFER && buffer <= 3);
    assert((point == GL_COLOR_ATTACHMENT0 && formats[buffer] == GL_RGBA16F) ||
           (point == GL_DEPTH_ATTACHMENT && formats[buffer] == GL_DEPTH_COMPONENT16) ||
           (point == GL_DEPTH_STENCIL_ATTACHMENT && formats[buffer] == GL_DEPTH24_STENCIL8));
    attached[id][buffer] = true;
}
GLenum APIENTRY status(GLuint id, GLenum) {
    const bool complete = attached[id][1] == (id <= 2) && attached[id][2] == (id == 1 || id == 4)
                          && attached[id][3] == (id == 3);
    return complete ? GL_FRAMEBUFFER_COMPLETE : GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
}
void APIENTRY framebuffer(GLenum target, GLuint id) { assert(target == GL_FRAMEBUFFER); frame = id; }
void APIENTRY enable(GLuint slot) { attributes |= 1u << slot; }
void APIENTRY disable(GLuint slot) { attributes &= ~(1u << slot); }
void APIENTRY pointer(GLuint slot, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *) {
    assert(slot < 8 && size >= 2 && size <= 4 && normalized == (type == GL_UNSIGNED_BYTE));
    strides[slot] = stride;
    types[slot] = type;
}
void APIENTRY enableState(GLenum what) { if (what == GL_BLEND) blend = true; }
void APIENTRY disableState(GLenum what) { assert(what == GL_BLEND); blend = false; }
void APIENTRY blendFunc(GLenum src, GLenum dst) { assert(src == GL_SRC_ALPHA && dst == GL_ONE_MINUS_SRC_ALPHA); }
void APIENTRY drawBuffer(GLenum target) { output = target; }
void APIENTRY colorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    assert(r == g && g == b && r == (output == GL_COLOR_ATTACHMENT0));
    alpha = a;
}
void APIENTRY draw(GLenum mode, GLint start, GLsizei count) {
    if (slowDraw) std::this_thread::sleep_for(std::chrono::milliseconds(25));
    assert(frame && current && bindings == 4 && units[0] != units[1]);
    assert(mode == GL_TRIANGLES && start == 0 && count == 3);
    assert(alpha == (!blend && output != GL_NONE));
    if (attributes == 1) {
        assert(strides[0] == 12 && types[0] == GL_FLOAT && alpha);
        std::fprintf(calls, "fullscreen %s\n", attached[frame][2] ? "depth" : "color");
        return;
    }
    assert(output == GL_NONE ? (frame == 3 || frame == 4) : frame == 1);
    std::fprintf(calls, "%s %x %d %d %s\n", frame == 3 ? "shadow16" : frame == 4 ? "shadow24" : blend ? "effect" : "mesh",
                 attributes, strides[0], strides[2],
                 types[2] == GL_HALF_FLOAT ? "half" : types[2] == GL_UNSIGNED_BYTE ? "byte" : "float");
}
GLenum APIENTRY error() { return GL_NO_ERROR; }
}  // namespace

int main(int count, char **args) {
    if (count < 3 || !(calls = std::fopen(args[2], "wb"))) return 9;
    const std::string mode = count > 4 ? args[4] : "";
    slowDraw = mode == "skip";
    std::map<size_t, Program> saved;
    std::setvbuf(calls, nullptr, _IONBF, 0);
    const std::map<std::string, void *> functions = {
#define HAS(name, function) {name, reinterpret_cast<void *>(function)}
        HAS("glCreateShader", createShader), HAS("glShaderSource", shaderSource), HAS("glCompileShader", compileShader),
        HAS("glDeleteShader", deleteShader), HAS("glCreateProgram", createProgram), HAS("glAttachShader", attachShader),
        HAS("glBindAttribLocation", bindAttribLocation), HAS("glProgramParameteri", programParameteri),
        HAS("glLinkProgram", linkProgram), HAS("glGetProgramiv", getProgramiv), HAS("glDeleteProgram", deleteProgram),
        HAS("glGetString", getString), HAS("glFinish", finish), HAS("glMaxShaderCompilerThreadsARB", maxThreads),
        HAS("glGenVertexArrays", generate), HAS("glBindVertexArray", bindArray), HAS("glGenBuffers", generate),
        HAS("glBindBuffer", bindBuffer), HAS("glBufferData", bufferData), HAS("glBindBufferBase", bindBase),
        HAS("glGetIntegerv", integer), HAS("glUseProgram", use), HAS("glGetActiveUniform", uniform),
        HAS("glGetUniformLocation", location), HAS("glUniform1i", set), HAS("glDrawArrays", draw), HAS("glGetError", error),
        HAS("glCreateFramebuffers", framebuffers), HAS("glCreateRenderbuffers", renderbuffers),
        HAS("glGetFragDataLocation", outputLocation),
        HAS("glNamedRenderbufferStorage", storage), HAS("glNamedFramebufferRenderbuffer", attach),
        HAS("glCheckNamedFramebufferStatus", status), HAS("glBindFramebuffer", framebuffer),
        HAS("glVertexAttribPointer", pointer), HAS("glEnableVertexAttribArray", enable),
        HAS("glDisableVertexAttribArray", disable), HAS("glDrawBuffer", drawBuffer), HAS("glColorMask", colorMask),
        HAS("glEnable", enableState), HAS("glDisable", disableState), HAS("glBlendFunc", blendFunc),
#undef HAS
    };
    return shader_build::run(std::fopen(args[1], "rb"), [&](const char *name) -> void * {
        const auto function = functions.find(name);
        return function == functions.end() || (count > 3 && function->first == args[3]) ? nullptr : function->second;
    }, [&](const shader_build::Library &library, const shader_build::Functions &, auto, const std::string &driver) {
        shader_build::Store store;
        store.fromSource = mode == "source";
        if (mode != "store" && mode != "battle" && mode != "cached" && !slowDraw) return store;
        assert(driver == "Vendor | Card | 4.5");
        store.line = "new\n";
        if (mode != "store") store.battle = std::min<size_t>(slowDraw ? 30 : 4, library.programs.size());
        store.load = [&](size_t index) -> GLuint {
            if (index % 5 && !saved.count(index) && mode != "cached" && !slowDraw) return 0;
            const auto id = createProgram();
            programs[id] = saved[index];
            programs[id].linked = true;
            programs[id].asked = 3;
            std::fprintf(calls, "loaded %zu\n", index);
            return id;
        };
        store.keep = [&](size_t index, GLuint program) {
            assert(programs.at(program).linked);
            if (mode != "store") saved[index] = programs.at(program);
            std::fprintf(calls, "kept %zu\n", index);
        };
        return store;
    }, [&](const shader_build::Library &library, const shader_build::Functions &gl, auto get) {
        shader_build::FirstDraw draws{};
        if (mode != "draw" || !draws.prepare(get)) return;
        shader_build::Builder builder{library, gl, {}, &draws};
        for (size_t i = 0; i < library.programs.size(); ++i) builder.add(i);
        builder.finish();
    });
}
