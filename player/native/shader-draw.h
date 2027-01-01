#pragma once
#include <GL/gl.h>
#include <GL/glext.h>
#include <string>
#include <vector>

namespace shader_build {
// On the Windows Radeon driver linking fills only part of the cache. The
// first draw can still hold up SwapBuffers for hundreds of milliseconds when
// a battle introduces many programs at once. Draw in the helper's private
// context, which is discarded when preparation ends.
struct FirstDraw {
    PFNGLUSEPROGRAMPROC use;
    PFNGLGETACTIVEUNIFORMPROC uniform;
    PFNGLGETUNIFORMLOCATIONPROC location;
    PFNGLUNIFORM1IPROC set;
    PFNGLGETFRAGDATALOCATIONPROC outputLocation;
    PFNGLBINDFRAMEBUFFERPROC bind;
    GLuint scene = 0, post = 0, depth16 = 0, depthStencil = 0;
    void (APIENTRY *draw)(GLenum, GLint, GLsizei);
    PFNGLVERTEXATTRIBPOINTERPROC pointer;
    PFNGLENABLEVERTEXATTRIBARRAYPROC enable;
    PFNGLDISABLEVERTEXATTRIBARRAYPROC disable;
    void (APIENTRY *drawBuffer)(GLenum);
    void (APIENTRY *colorMask)(GLboolean, GLboolean, GLboolean, GLboolean);
    void (APIENTRY *enableState)(GLenum);
    void (APIENTRY *disableState)(GLenum);
    GLenum (APIENTRY *error)();

    template<class Get> bool prepare(Get get) {
        PFNGLGENVERTEXARRAYSPROC genArrays;
        PFNGLBINDVERTEXARRAYPROC bindArray;
        PFNGLGENBUFFERSPROC genBuffers;
        PFNGLBINDBUFFERPROC bindBuffer;
        PFNGLBUFFERDATAPROC bufferData;
        PFNGLBINDBUFFERBASEPROC bindBase;
        void (APIENTRY *integer)(GLenum, GLint *);
        PFNGLCREATEFRAMEBUFFERSPROC createFramebuffers;
        PFNGLCREATERENDERBUFFERSPROC createRenderbuffers;
        PFNGLNAMEDRENDERBUFFERSTORAGEPROC storage;
        PFNGLNAMEDFRAMEBUFFERRENDERBUFFERPROC attach;
        PFNGLCHECKNAMEDFRAMEBUFFERSTATUSPROC status;
        void (APIENTRY *blend)(GLenum, GLenum);
        if (!get(genArrays, "glGenVertexArrays") || !get(bindArray, "glBindVertexArray") ||
            !get(genBuffers, "glGenBuffers") || !get(bindBuffer, "glBindBuffer") ||
            !get(bufferData, "glBufferData") || !get(bindBase, "glBindBufferBase") ||
            !get(integer, "glGetIntegerv") || !get(use, "glUseProgram") ||
            !get(uniform, "glGetActiveUniform") || !get(location, "glGetUniformLocation") ||
            !get(set, "glUniform1i") || !get(draw, "glDrawArrays") || !get(error, "glGetError") ||
            !get(createFramebuffers, "glCreateFramebuffers") || !get(createRenderbuffers, "glCreateRenderbuffers") ||
            !get(storage, "glNamedRenderbufferStorage") || !get(attach, "glNamedFramebufferRenderbuffer") ||
            !get(status, "glCheckNamedFramebufferStatus") || !get(bind, "glBindFramebuffer") ||
            !get(pointer, "glVertexAttribPointer") || !get(enable, "glEnableVertexAttribArray") ||
            !get(disable, "glDisableVertexAttribArray") || !get(drawBuffer, "glDrawBuffer") ||
            !get(colorMask, "glColorMask") || !get(enableState, "glEnable") || !get(disableState, "glDisable") ||
            !get(blend, "glBlendFunc") || !get(outputLocation, "glGetFragDataLocation")) return false;

        // Match Unity's battle target. Even the depth/stencil attachment
        // changes the cache key. Nothing in this context is ever presented.
        GLuint buffers[3]{};
        createFramebuffers(1, &scene);
        createFramebuffers(1, &post);
        createFramebuffers(1, &depth16);
        createFramebuffers(1, &depthStencil);
        createRenderbuffers(3, buffers);
        storage(buffers[0], GL_RGBA16F, 16, 16);
        storage(buffers[1], GL_DEPTH24_STENCIL8, 16, 16);
        storage(buffers[2], GL_DEPTH_COMPONENT16, 16, 16);
        attach(scene, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, buffers[0]);
        attach(scene, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, buffers[1]);
        attach(post, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, buffers[0]);
        attach(depth16, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, buffers[2]);
        attach(depthStencil, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, buffers[1]);
        for (auto target : {scene, post, depth16, depthStencil})
            if (status(target, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
        enableState(GL_DEPTH_TEST);
        blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        // Zero-filled vertex data and a valid buffer for every uniform block,
        // including those with explicit bindings.
        GLint bytes = 0, bindings = 0;
        integer(GL_MAX_UNIFORM_BLOCK_SIZE, &bytes);
        integer(GL_MAX_UNIFORM_BUFFER_BINDINGS, &bindings);
        if (bytes < 3 * 76 || bindings <= 0) return false;
        GLuint array = 0, buffer = 0;
        genArrays(1, &array);
        bindArray(array);
        genBuffers(1, &buffer);
        bindBuffer(GL_UNIFORM_BUFFER, buffer);
        bufferData(GL_UNIFORM_BUFFER, bytes, std::vector<char>(bytes).data(), GL_STATIC_DRAW);
        for (GLint i = 0; i < bindings; ++i) bindBase(GL_UNIFORM_BUFFER, i, buffer);
        bindBuffer(GL_ARRAY_BUFFER, buffer);
        return error() == GL_NO_ERROR;
    }

    struct Layout {
        bool normal, tangent, color, uv1, uv2, uv3, positionOnly;
    };
    // These are Unity's vertex input names in the collected shader pairs.
    // In this game's battle passes, TEXCOORD2 occurs on both particles and
    // meshes. TEXCOORD3 distinguishes the meshes, including shadow casters.
    static Layout layout(const std::string &names) {
        const auto has = [&](const char *name) { return names.find(name) != std::string::npos; };
        return {has("in_NORMAL0"), has("in_TANGENT0"), has("in_COLOR0"),
                has("in_TEXCOORD1"), has("in_TEXCOORD2"), has("in_TEXCOORD3"), names == "in_POSITION0"};
    }

    bool run(PFNGLGETPROGRAMIVPROC getProgramiv, GLuint program, Layout layout) const {
        if (!layout.uv2 && !layout.positionOnly) return false;
        use(program);
        // GL rejects a draw when active samplers of different types share
        // a texture unit, even when the triangle covers no pixels.
        GLint count = 0;
        getProgramiv(program, GL_ACTIVE_UNIFORMS, &count);
        for (GLint i = 0; i < count; ++i) {
            char name[256];
            GLint size, unit;
            GLenum type;
            uniform(program, i, sizeof name, nullptr, &size, &type, name);
            switch (type) {
            case GL_SAMPLER_2D: unit = 0; break;
            case GL_SAMPLER_3D: unit = 1; break;
            case GL_SAMPLER_CUBE: unit = 2; break;
            case GL_SAMPLER_2D_SHADOW: unit = 3; break;
            case GL_SAMPLER_2D_ARRAY: unit = 4; break;
            case GL_SAMPLER_2D_MULTISAMPLE: unit = 5; break;
            default: continue;
            }
            set(location(program, name), unit);
        }
        // Radeon specializes the program for the enabled attributes, formats
        // and strides. Reproduce the common Unity battle streams. The values
        // can all come from offset zero because we only need a degenerate draw.
        // This game's shadow casters can have normals and a dummy color
        // output. Unity names that output SV_TARGET0, while the matching
        // color pass writes SV_Target0. Both are active on Radeon.
        const bool shadow = layout.uv3 && outputLocation(program, "SV_TARGET0") == 0;
        const bool effect = layout.uv2 && !layout.uv3 && !shadow;
        // Casters with normal offsets write a 16-bit shadow map. The
        // other depth pass shares the scene's depth/stencil format.
        bind(GL_FRAMEBUFFER, shadow ? (layout.normal ? depth16 : depthStencil) : scene);
        (effect ? enableState : disableState)(GL_BLEND);
        drawBuffer(shadow ? GL_NONE : GL_COLOR_ATTACHMENT0);
        colorMask(!shadow, !shadow, !shadow, !effect && !shadow);
        GLuint slot = 0;
        const auto attribute = [&](int size, GLenum type, int stride) {
            enable(slot);
            pointer(slot++, size, type, type == GL_UNSIGNED_BYTE, stride, nullptr);
        };
        const auto submit = [&] {
            while (slot < 8) disable(slot++);
            draw(GL_TRIANGLES, 0, 3);
            slot = 0;
        };
        if (layout.positionOnly) {
            // Full-screen passes use both intermediate color-only targets
            // and the scene target. Both draw the same float3 triangle.
            attribute(3, GL_FLOAT, 12);
            submit();
            bind(GL_FRAMEBUFFER, post);
            draw(GL_TRIANGLES, 0, 3);
        } else if (effect) {
            // Particles have a 76-byte stream with four-component UVs.
            attribute(3, GL_FLOAT, 76);
            if (layout.normal) attribute(3, GL_FLOAT, 76);
            if (layout.color) attribute(4, GL_UNSIGNED_BYTE, 76);
            for (int i = 0; i < 3; ++i) attribute(4, GL_FLOAT, 76);
            submit();
        } else {
            // Packed meshes interleave all attributes. Skinned meshes have a
            // separate stream for texture coordinates and optional color.
            // Strides below are in bytes, measured at the game's draw calls.
            const auto mesh = [&](int stride, int uvStride, bool color, GLenum uvType = GL_HALF_FLOAT) {
                const bool packed = stride == uvStride;
                attribute(3, GL_FLOAT, stride);
                if (layout.normal) attribute(packed ? 4 : 3, packed ? GL_HALF_FLOAT : GL_FLOAT, stride);
                if (layout.tangent) attribute(4, packed ? GL_HALF_FLOAT : GL_FLOAT, stride);
                if (layout.color) {
                    if (color) attribute(4, GL_UNSIGNED_BYTE, uvStride);
                    else disable(slot++);
                }
                for (int i = 0; i < 3 + layout.uv1; ++i) attribute(2, uvType, uvStride);
                submit();
            };
            if (!layout.uv1) {
                mesh(40, 4, false);
                mesh(40, 8, false);
                mesh(40, 8, false, GL_FLOAT);
                mesh(40, 12, true);
            }
            mesh(40, 40, true);
            mesh(36, 36, false);
        }
        use(0);
        return true;
    }
};
}  // namespace shader_build
