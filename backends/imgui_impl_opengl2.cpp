// dear imgui: Renderer Backend for OpenGL2 (legacy OpenGL, fixed pipeline)
// This needs to be used along with a Platform Backend (e.g. GLFW, SDL, Win32, custom..)

// Implemented features:
//  [X] Renderer: User texture binding. Use 'GLuint' OpenGL texture as texture identifier. Read the FAQ about ImTextureID/ImTextureRef!
//  [X] Renderer: Texture updates support for dynamic font atlas (ImGuiBackendFlags_RendererHasTextures).
// Missing features or Issues:
//  [ ] Renderer: Large meshes support (64k+ vertices) even with 16-bit indices (ImGuiBackendFlags_RendererHasVtxOffset).
//  [ ] Renderer: Use of DrawCallback_SetSamplerLinear, DrawCallback_SetSamplerNearest is emulated by poking to glTexParameter(), as legacy OpenGL doesn't have glBindSampler().

// You can use unmodified imgui_impl_* files in your project. See examples/ folder for examples of using this.
// Prefer including the entire imgui/ repository into your project (either as a copy or as a submodule), and only build the backends you need.
// Learn about Dear ImGui:
// - FAQ                  https://dearimgui.com/faq
// - Getting Started      https://dearimgui.com/getting-started
// - Documentation        https://dearimgui.com/docs (same as your local docs/ folder).
// - Introduction, links and more at the top of imgui.cpp

// **DO NOT USE THIS CODE IF YOUR CODE/ENGINE IS USING MODERN OPENGL (SHADERS, VBO, VAO, etc.)**
// **Prefer using the code in imgui_impl_opengl3.cpp**
// This code is mostly provided as a reference to learn how ImGui integration works, because it is shorter to read.
// If your code is using GL3+ context or any semi modern OpenGL calls, using this is likely to make everything more
// complicated, will require your code to reset every single OpenGL attributes to their initial state, and might
// confuse your GPU driver.
// The GL2 code is unable to reset attributes or even call e.g. "glUseProgram(0)" because they don't exist in that API.

// CHANGELOG
// (minor and older changes stripped away, please see git history for details)
//  2026-09-17: OpenGL: Added support for platform_io.DrawCallback_SetSamplerFromTex. (#9378)
//  2026-09-07: OpenGL: Round framebuffer dimensions to the nearest integer instead of truncating them. (#9538, 9515, #8628)
//  2026-07-15: OpenGL: Backup and restore GL_UNPACK_ROW_LENGTH and GL_UNPACK_ALIGNMENT in UpdateTexture() to avoid corrupting caller GL state. (#8802, #9473)
//  2026-04-23: OpenGL: Added support for standard draw callbacks (in platform_io): DrawCallback_ResetRenderState, DrawCallback_SetSamplerLinear, DrawCallback_SetSamplerNearest. (#9378)
//  2026-03-12: OpenGL: Fixed invalid assert in ImGui_ImplOpenGL3_UpdateTexture() if ImTextureID_Invalid is defined to be != 0, which became the default since 2026-03-12. (#9295)
//  2025-09-18: Call platform_io.ClearRendererHandlers() on shutdown.
//  2025-07-15: OpenGL: Set GL_UNPACK_ALIGNMENT to 1 before updating textures. (#8802)
//  2025-06-11: OpenGL: Added support for ImGuiBackendFlags_RendererHasTextures, for dynamic font atlas. Removed ImGui_ImplOpenGL2_CreateFontsTexture() and ImGui_ImplOpenGL2_DestroyFontsTexture().
//  2024-10-07: OpenGL: Changed default texture sampler to Clamp instead of Repeat/Wrap.
//  2024-06-28: OpenGL: ImGui_ImplOpenGL2_NewFrame() recreates font texture if it has been destroyed by ImGui_ImplOpenGL2_DestroyFontsTexture(). (#7748)
//  2022-10-11: Using 'nullptr' instead of 'NULL' as per our switch to C++11.
//  2021-12-08: OpenGL: Fixed mishandling of the ImDrawCmd::IdxOffset field! This is an old bug but it never had an effect until some internal rendering changes in 1.86.
//  2021-06-29: Reorganized backend to pull data from a single structure to facilitate usage with multiple-contexts (all g_XXXX access changed to bd->XXXX).
//  2021-05-19: OpenGL: Replaced direct access to ImDrawCmd::TextureId with a call to ImDrawCmd::GetTexID(). (will become a requirement)
//  2021-01-03: OpenGL: Backup, setup and restore GL_SHADE_MODEL state, disable GL_STENCIL_TEST and disable GL_NORMAL_ARRAY client state to increase compatibility with legacy OpenGL applications.
//  2020-01-23: OpenGL: Backup, setup and restore GL_TEXTURE_ENV to increase compatibility with legacy OpenGL applications.
//  2019-04-30: OpenGL: Added support for special ImDrawCallback_ResetRenderState callback to reset render state.
//  2019-02-11: OpenGL: Projecting clipping rectangles correctly using draw_data->FramebufferScale to allow multi-viewports for retina display.
//  2018-11-30: Misc: Setting up io.BackendRendererName so it can be displayed in the About Window.
//  2018-08-03: OpenGL: Disabling/restoring GL_LIGHTING and GL_COLOR_MATERIAL to increase compatibility with legacy OpenGL applications.
//  2018-06-08: Misc: Extracted imgui_impl_opengl2.cpp/.h away from the old combined GLFW/SDL+OpenGL2 examples.
//  2018-06-08: OpenGL: Use draw_data->DisplayPos and draw_data->DisplaySize to setup projection matrix and clipping rectangle.
//  2018-02-16: Misc: Obsoleted the io.RenderDrawListsFn callback and exposed ImGui_ImplOpenGL2_RenderDrawData() in the .h file so you can call it yourself.
//  2017-09-01: OpenGL: Save and restore current polygon mode.
//  2016-09-10: OpenGL: Uploading font texture as RGBA32 to increase compatibility with users shaders (not ideal).
//  2016-09-05: OpenGL: Fixed save and restore of current scissor rectangle.

#include "imgui.h"
#ifndef IMGUI_DISABLE
#include "imgui_impl_opengl2.h"
#include <stdint.h>     // intptr_t

// Clang/GCC warnings with -Weverything
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-macros"                      // warning: macro is not used
#pragma clang diagnostic ignored "-Wnonportable-system-include-path"
#endif

// Include OpenGL header (without an OpenGL loader) requires a bit of fiddling
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <stddef.h>     // offsetof, ptrdiff_t
#include <string.h>     // memcpy, memset
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

// [Debugging]
//#define IMGUI_IMPL_OPENGL_DEBUG
#ifdef IMGUI_IMPL_OPENGL_DEBUG
#include <stdio.h>
#define GL_CALL(_CALL)      do { _CALL; GLenum gl_err = glGetError(); if (gl_err != 0) fprintf(stderr, "GL error 0x%x returned from '%s'.\n", gl_err, #_CALL); } while (0)  // Call with error check
#else
#define GL_CALL(_CALL)      _CALL   // Call without error check
#endif

// ---- OpenGL 3.30 Streaming VBO/EBO Fast Path + Rhiden Pass Bridge -----------
// Zero thread_local, zero static non-POD init, zero header breaks.
// Falls back cleanly to legacy GL2 client arrays whenever GL 3.30 entry points are unavailable.

#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM 0x8B8D
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING 0x8894
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_MAP_WRITE_BIT
#define GL_MAP_WRITE_BIT 0x0002
#endif
#ifndef GL_MAP_INVALIDATE_BUFFER_BIT
#define GL_MAP_INVALIDATE_BUFFER_BIT 0x0008
#endif
#ifndef GL_MAP_UNSYNCHRONIZED_BIT
#define GL_MAP_UNSYNCHRONIZED_BIT 0x0020
#endif
#ifndef GL_MAP_PERSISTENT_BIT
#define GL_MAP_PERSISTENT_BIT 0x0040
#endif
#ifndef GL_MAP_COHERENT_BIT
#define GL_MAP_COHERENT_BIT 0x0080
#endif
#ifndef GL_SYNC_GPU_COMMANDS_COMPLETE
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#endif
#ifndef GL_SYNC_FLUSH_COMMANDS_BIT
#define GL_SYNC_FLUSH_COMMANDS_BIT 0x00000001
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE 0x84E0
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_SAMPLER_BINDING
#define GL_SAMPLER_BINDING 0x8919
#endif
#ifndef GL_BLEND_SRC_RGB
#define GL_BLEND_SRC_RGB 0x80C9
#endif
#ifndef GL_BLEND_DST_RGB
#define GL_BLEND_DST_RGB 0x80C8
#endif
#ifndef GL_BLEND_SRC_ALPHA
#define GL_BLEND_SRC_ALPHA 0x80CB
#endif
#ifndef GL_BLEND_DST_ALPHA
#define GL_BLEND_DST_ALPHA 0x80CA
#endif
#ifndef GL_BLEND_EQUATION_RGB
#define GL_BLEND_EQUATION_RGB 0x8009
#endif
#ifndef GL_BLEND_EQUATION_ALPHA
#define GL_BLEND_EQUATION_ALPHA 0x883D
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD 0x8006
#endif
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif

// Shared plain-POD bridge exposed via ImGui::GetPlatformIO().Renderer_RenderState.
// Exact ABI mirrored by RhidenGlBackend and WorldPanel (no cross-includes required).
struct ImGuiGl3PassBridge
{
    unsigned int        magic;              // 0x52484733u ("RHG3")
    unsigned int        version;            // 2u
    int                 fbW, fbH;
    int                 vpX, vpY;
    float               dispPosX, dispPosY;
    float               scaleX, scaleY;
    const ImDrawData*   activeDrawData;
    bool                gl3Active;
    bool                imguiStateDirty;
    unsigned int        activeProgram;
    unsigned int        activeVao;
    unsigned int        activeTex0;
    int                 scissorEnabled;     // -1 unknown, 0 off, 1 on
    int                 scissorBox[4];
    int                 blendEnabled;       // -1 unknown, 0 off, 1 on
    bool                premulBlendSet;
    void*               scopedPassCtx;
    void              (*ensureCapturedFn)(void* ctx);
    int                 viewport[4];        // Current GL viewport (valid when viewportValid)
    bool                viewportValid;
    unsigned int        drawFbo;            // Current GL_DRAW_FRAMEBUFFER_BINDING (valid when drawFboValid)
    unsigned int        readFbo;            // Current GL_READ_FRAMEBUFFER_BINDING (valid when drawFboValid)
    int                 defaultDrawBuf;     // GL_DRAW_BUFFER when drawFbo == 0
    bool                drawFboValid;
};

static const unsigned int kImGuiGl3BridgeMagic = 0x52484733u;
static const unsigned int kImGuiGl3BridgeVersion = 2u;

struct ImGui_ImplOpenGL2_Gl3Funcs
{
    GLuint (APIENTRY* createShader)(GLenum);
    void   (APIENTRY* shaderSource)(GLuint, GLsizei, const char* const*, const GLint*);
    void   (APIENTRY* compileShader)(GLuint);
    void   (APIENTRY* deleteShader)(GLuint);
    void   (APIENTRY* getShaderiv)(GLuint, GLenum, GLint*);

    GLuint (APIENTRY* createProgram)();
    void   (APIENTRY* attachShader)(GLuint, GLuint);
    void   (APIENTRY* linkProgram)(GLuint);
    void   (APIENTRY* deleteProgram)(GLuint);
    void   (APIENTRY* getProgramiv)(GLuint, GLenum, GLint*);
    void   (APIENTRY* useProgram)(GLuint);

    GLint  (APIENTRY* getUniformLocation)(GLuint, const char*);
    void   (APIENTRY* uniform1i)(GLint, GLint);
    void   (APIENTRY* uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);

    void   (APIENTRY* genVertexArrays)(GLsizei, GLuint*);
    void   (APIENTRY* deleteVertexArrays)(GLsizei, const GLuint*);
    void   (APIENTRY* bindVertexArray)(GLuint);

    void   (APIENTRY* genBuffers)(GLsizei, GLuint*);
    void   (APIENTRY* deleteBuffers)(GLsizei, const GLuint*);
    void   (APIENTRY* bindBuffer)(GLenum, GLuint);
    void   (APIENTRY* bufferData)(GLenum, ptrdiff_t, const void*, GLenum);
    void   (APIENTRY* bufferSubData)(GLenum, ptrdiff_t, ptrdiff_t, const void*);
    void   (APIENTRY* bufferStorage)(GLenum, ptrdiff_t, const void*, GLbitfield);
    void*  (APIENTRY* mapBufferRange)(GLenum, ptrdiff_t, ptrdiff_t, GLbitfield);
    GLboolean (APIENTRY* unmapBuffer)(GLenum);
    void*  (APIENTRY* fenceSync)(GLenum, GLbitfield);
    GLenum (APIENTRY* clientWaitSync)(void*, GLbitfield, unsigned long long);
    void   (APIENTRY* deleteSync)(void*);

    void   (APIENTRY* enableVertexAttribArray)(GLuint);
    void   (APIENTRY* vertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void   (APIENTRY* drawElementsBaseVertex)(GLenum, GLsizei, GLenum, const void*, GLint);

    void   (APIENTRY* activeTexture)(GLenum);
    void   (APIENTRY* blendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
    void   (APIENTRY* blendEquationSeparate)(GLenum, GLenum);
    void   (APIENTRY* bindSampler)(GLuint, GLuint);
};

struct ImGuiGl3StreamRing
{
    GLuint          buf;
    int             quarterElems;
    int             totalElems;
    int             elemSize;
    int             curQuarter;
    int             cursorElem;
    bool            persistent;
    bool            unsyncRing;
    unsigned char*  mapped;
    void*           fences[4];
};

// OpenGL data
struct ImGui_ImplOpenGL2_Data
{
    bool                        UseTexParameterToSetSampler;
    GLuint                      NextSampler;
    ImGuiGl3PassBridge          Bridge;

    bool                        Gl3Attempted;
    bool                        Gl3Ready;
#if defined(_WIN32)
    HGLRC                       Gl3Context;
#else
    void*                       Gl3Context;
#endif
    ImGui_ImplOpenGL2_Gl3Funcs  Gl3;
    GLuint                      Gl3Prog;
    GLint                       Gl3LocScaleOff;
    GLuint                      Gl3Vao;
    GLuint                      Gl3Vbo;
    GLuint                      Gl3Ebo;
    ImGuiGl3StreamRing          Gl3VtxRing;
    ImGuiGl3StreamRing          Gl3IdxRing;
    ImDrawVert*                 Gl3CpuVtx;
    int                         Gl3CpuVtxCap;
    ImDrawIdx*                  Gl3CpuIdx;
    int                         Gl3CpuIdxCap;

    ImGui_ImplOpenGL2_Data()
    {
        memset((void*)this, 0, sizeof(*this));
        Bridge.magic = kImGuiGl3BridgeMagic;
        Bridge.version = kImGuiGl3BridgeVersion;
        Bridge.scissorEnabled = -1;
        Bridge.scissorBox[2] = -1;
        Bridge.blendEnabled = -1;
        Gl3LocScaleOff = -1;
    }
};

#if defined(_WIN32)
static void* ImGui_ImplOpenGL2_LoadProc(const char* name)
{
    PROC p = wglGetProcAddress(name);
    uintptr_t bits = (uintptr_t)p;
    if (bits == 0 || bits == 1 || bits == 2 || bits == 3 || bits == (uintptr_t)-1)
        return nullptr;
    return (void*)p;
}

static bool ImGui_ImplOpenGL2_LoadGl3Funcs(ImGui_ImplOpenGL2_Gl3Funcs& fn)
{
    memset(&fn, 0, sizeof(fn));
    fn.createShader           = (decltype(fn.createShader))ImGui_ImplOpenGL2_LoadProc("glCreateShader");
    fn.shaderSource           = (decltype(fn.shaderSource))ImGui_ImplOpenGL2_LoadProc("glShaderSource");
    fn.compileShader          = (decltype(fn.compileShader))ImGui_ImplOpenGL2_LoadProc("glCompileShader");
    fn.deleteShader           = (decltype(fn.deleteShader))ImGui_ImplOpenGL2_LoadProc("glDeleteShader");
    fn.getShaderiv            = (decltype(fn.getShaderiv))ImGui_ImplOpenGL2_LoadProc("glGetShaderiv");
    fn.createProgram          = (decltype(fn.createProgram))ImGui_ImplOpenGL2_LoadProc("glCreateProgram");
    fn.attachShader           = (decltype(fn.attachShader))ImGui_ImplOpenGL2_LoadProc("glAttachShader");
    fn.linkProgram            = (decltype(fn.linkProgram))ImGui_ImplOpenGL2_LoadProc("glLinkProgram");
    fn.deleteProgram          = (decltype(fn.deleteProgram))ImGui_ImplOpenGL2_LoadProc("glDeleteProgram");
    fn.getProgramiv           = (decltype(fn.getProgramiv))ImGui_ImplOpenGL2_LoadProc("glGetProgramiv");
    fn.useProgram             = (decltype(fn.useProgram))ImGui_ImplOpenGL2_LoadProc("glUseProgram");
    fn.getUniformLocation     = (decltype(fn.getUniformLocation))ImGui_ImplOpenGL2_LoadProc("glGetUniformLocation");
    fn.uniform1i              = (decltype(fn.uniform1i))ImGui_ImplOpenGL2_LoadProc("glUniform1i");
    fn.uniform4f              = (decltype(fn.uniform4f))ImGui_ImplOpenGL2_LoadProc("glUniform4f");
    fn.genVertexArrays        = (decltype(fn.genVertexArrays))ImGui_ImplOpenGL2_LoadProc("glGenVertexArrays");
    fn.deleteVertexArrays     = (decltype(fn.deleteVertexArrays))ImGui_ImplOpenGL2_LoadProc("glDeleteVertexArrays");
    fn.bindVertexArray        = (decltype(fn.bindVertexArray))ImGui_ImplOpenGL2_LoadProc("glBindVertexArray");
    fn.genBuffers             = (decltype(fn.genBuffers))ImGui_ImplOpenGL2_LoadProc("glGenBuffers");
    fn.deleteBuffers          = (decltype(fn.deleteBuffers))ImGui_ImplOpenGL2_LoadProc("glDeleteBuffers");
    fn.bindBuffer             = (decltype(fn.bindBuffer))ImGui_ImplOpenGL2_LoadProc("glBindBuffer");
    fn.bufferData             = (decltype(fn.bufferData))ImGui_ImplOpenGL2_LoadProc("glBufferData");
    fn.bufferSubData          = (decltype(fn.bufferSubData))ImGui_ImplOpenGL2_LoadProc("glBufferSubData");
    fn.bufferStorage          = (decltype(fn.bufferStorage))ImGui_ImplOpenGL2_LoadProc("glBufferStorage");
    fn.mapBufferRange         = (decltype(fn.mapBufferRange))ImGui_ImplOpenGL2_LoadProc("glMapBufferRange");
    fn.unmapBuffer            = (decltype(fn.unmapBuffer))ImGui_ImplOpenGL2_LoadProc("glUnmapBuffer");
    fn.fenceSync              = (decltype(fn.fenceSync))ImGui_ImplOpenGL2_LoadProc("glFenceSync");
    fn.clientWaitSync         = (decltype(fn.clientWaitSync))ImGui_ImplOpenGL2_LoadProc("glClientWaitSync");
    fn.deleteSync             = (decltype(fn.deleteSync))ImGui_ImplOpenGL2_LoadProc("glDeleteSync");
    fn.enableVertexAttribArray= (decltype(fn.enableVertexAttribArray))ImGui_ImplOpenGL2_LoadProc("glEnableVertexAttribArray");
    fn.vertexAttribPointer    = (decltype(fn.vertexAttribPointer))ImGui_ImplOpenGL2_LoadProc("glVertexAttribPointer");
    fn.drawElementsBaseVertex = (decltype(fn.drawElementsBaseVertex))ImGui_ImplOpenGL2_LoadProc("glDrawElementsBaseVertex");
    fn.activeTexture          = (decltype(fn.activeTexture))ImGui_ImplOpenGL2_LoadProc("glActiveTexture");
    fn.blendFuncSeparate      = (decltype(fn.blendFuncSeparate))ImGui_ImplOpenGL2_LoadProc("glBlendFuncSeparate");
    fn.blendEquationSeparate  = (decltype(fn.blendEquationSeparate))ImGui_ImplOpenGL2_LoadProc("glBlendEquationSeparate");
    fn.bindSampler            = (decltype(fn.bindSampler))ImGui_ImplOpenGL2_LoadProc("glBindSampler");

    return fn.createShader && fn.shaderSource && fn.compileShader && fn.deleteShader && fn.getShaderiv &&
           fn.createProgram && fn.attachShader && fn.linkProgram && fn.deleteProgram && fn.getProgramiv && fn.useProgram &&
           fn.getUniformLocation && fn.uniform1i && fn.uniform4f &&
           fn.genVertexArrays && fn.deleteVertexArrays && fn.bindVertexArray &&
           fn.genBuffers && fn.deleteBuffers && fn.bindBuffer && fn.bufferData && fn.bufferSubData &&
           fn.enableVertexAttribArray && fn.vertexAttribPointer && fn.drawElementsBaseVertex &&
           fn.activeTexture && fn.blendFuncSeparate && fn.blendEquationSeparate;
}
#endif

static void ImGui_ImplOpenGL2_ResetGl3Handles(ImGui_ImplOpenGL2_Data* bd)
{
    bd->Gl3Ready = false;
    bd->Gl3Prog = 0;
    bd->Gl3LocScaleOff = -1;
    bd->Gl3Vao = 0;
    bd->Gl3Vbo = 0;
    bd->Gl3Ebo = 0;
    memset(&bd->Gl3VtxRing, 0, sizeof(bd->Gl3VtxRing));
    memset(&bd->Gl3IdxRing, 0, sizeof(bd->Gl3IdxRing));
}

static void ImGui_ImplOpenGL2_DestroyGl3Objects(ImGui_ImplOpenGL2_Data* bd)
{
#if defined(_WIN32)
    HGLRC cur = wglGetCurrentContext();
    if (bd->Gl3Ready && cur != nullptr && cur == bd->Gl3Context)
    {
        if (bd->Gl3.deleteSync)
        {
            for (int i = 0; i < 4; ++i)
            {
                if (bd->Gl3VtxRing.fences[i]) bd->Gl3.deleteSync(bd->Gl3VtxRing.fences[i]);
                if (bd->Gl3IdxRing.fences[i]) bd->Gl3.deleteSync(bd->Gl3IdxRing.fences[i]);
            }
        }
        if (bd->Gl3.unmapBuffer && bd->Gl3.bindBuffer)
        {
            if (bd->Gl3VtxRing.mapped && bd->Gl3Vbo)
            {
                bd->Gl3.bindBuffer(GL_ARRAY_BUFFER, bd->Gl3Vbo);
                bd->Gl3.unmapBuffer(GL_ARRAY_BUFFER);
            }
            if (bd->Gl3IdxRing.mapped && bd->Gl3Ebo)
            {
                // Unmap via GL_ARRAY_BUFFER so an external caller's VAO EBO binding is never disturbed.
                bd->Gl3.bindBuffer(GL_ARRAY_BUFFER, bd->Gl3Ebo);
                bd->Gl3.unmapBuffer(GL_ARRAY_BUFFER);
            }
            bd->Gl3.bindBuffer(GL_ARRAY_BUFFER, 0);
        }
        if (bd->Gl3Vao && bd->Gl3.deleteVertexArrays) bd->Gl3.deleteVertexArrays(1, &bd->Gl3Vao);
        if (bd->Gl3Vbo && bd->Gl3.deleteBuffers)      bd->Gl3.deleteBuffers(1, &bd->Gl3Vbo);
        if (bd->Gl3Ebo && bd->Gl3.deleteBuffers)      bd->Gl3.deleteBuffers(1, &bd->Gl3Ebo);
        if (bd->Gl3Prog && bd->Gl3.deleteProgram)     bd->Gl3.deleteProgram(bd->Gl3Prog);
    }
#endif
    ImGui_ImplOpenGL2_ResetGl3Handles(bd);
    bd->Gl3Context = nullptr;
    bd->Gl3Attempted = false;
}

static void ImGui_ImplOpenGL2_InitRing(const ImGui_ImplOpenGL2_Gl3Funcs& gl3, ImGuiGl3StreamRing& r,
                                       GLenum target, GLuint& bufHandle, int quarterElems, int elemSize)
{
    memset(&r, 0, sizeof(r));
    r.buf = bufHandle;
    r.quarterElems = quarterElems;
    r.totalElems = quarterElems * 4;
    r.elemSize = elemSize;
    const ptrdiff_t totalBytes = (ptrdiff_t)r.totalElems * (ptrdiff_t)elemSize;

    if (gl3.bufferStorage && gl3.mapBufferRange && gl3.unmapBuffer &&
        gl3.fenceSync && gl3.clientWaitSync && gl3.deleteSync)
    {
        while (glGetError() != GL_NO_ERROR) {}
        const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
        gl3.bufferStorage(target, totalBytes, nullptr, flags);
        if (glGetError() == GL_NO_ERROR)
        {
            void* ptr = gl3.mapBufferRange(target, 0, totalBytes, flags);
            if (ptr != nullptr && glGetError() == GL_NO_ERROR)
            {
                r.mapped = (unsigned char*)ptr;
                r.persistent = true;
                return;
            }
            if (ptr != nullptr)
                gl3.unmapBuffer(target);
            // Immutable storage failed map: recreate mutable buffer for fallback path.
            gl3.deleteBuffers(1, &bufHandle);
            bufHandle = 0;
            gl3.genBuffers(1, &bufHandle);
            r.buf = bufHandle;
            gl3.bindBuffer(target, bufHandle);
        }
        while (glGetError() != GL_NO_ERROR) {}
    }

    if (gl3.mapBufferRange && gl3.unmapBuffer && bufHandle != 0)
    {
        while (glGetError() != GL_NO_ERROR) {}
        gl3.bufferData(target, totalBytes, nullptr, GL_STREAM_DRAW);
        if (glGetError() == GL_NO_ERROR)
        {
            r.unsyncRing = true;
            return;
        }
        while (glGetError() != GL_NO_ERROR) {}
    }
}

static int ImGui_ImplOpenGL2_ReservePersistent(const ImGui_ImplOpenGL2_Gl3Funcs& gl3, ImGuiGl3StreamRing& r,
                                               int count, int alignElems)
{
    const int step = (alignElems > 1) ? ((count + alignElems - 1) & ~(alignElems - 1)) : count;
    const int qEnd = (r.curQuarter + 1) * r.quarterElems;
    if (r.cursorElem + step > qEnd)
    {
        if (r.fences[r.curQuarter])
            gl3.deleteSync(r.fences[r.curQuarter]);
        r.fences[r.curQuarter] = gl3.fenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        r.curQuarter = (r.curQuarter + 1) & 3;
        r.cursorElem = r.curQuarter * r.quarterElems;
        if (r.fences[r.curQuarter])
        {
            gl3.clientWaitSync(r.fences[r.curQuarter], GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ULL);
            gl3.deleteSync(r.fences[r.curQuarter]);
            r.fences[r.curQuarter] = nullptr;
        }
    }
    const int start = r.cursorElem;
    r.cursorElem += step;
    return start;
}

static int ImGui_ImplOpenGL2_ReserveUnsync(const ImGui_ImplOpenGL2_Gl3Funcs& gl3, ImGuiGl3StreamRing& r,
                                           GLenum target, int count, int alignElems)
{
    const int step = (alignElems > 1) ? ((count + alignElems - 1) & ~(alignElems - 1)) : count;
    if (r.cursorElem + step > r.totalElems)
    {
        const ptrdiff_t totalBytes = (ptrdiff_t)r.totalElems * (ptrdiff_t)r.elemSize;
        gl3.bufferData(target, totalBytes, nullptr, GL_STREAM_DRAW);
        r.cursorElem = 0;
    }
    const int start = r.cursorElem;
    r.cursorElem += step;
    return start;
}

static bool ImGui_ImplOpenGL2_EnsureGl3Objects(ImGui_ImplOpenGL2_Data* bd)
{
#if !defined(_WIN32)
    IM_UNUSED(bd);
    return false;
#else
    HGLRC cur = wglGetCurrentContext();
    if (!cur)
        return false;
    if (bd->Gl3Context == cur && bd->Gl3Attempted)
        return bd->Gl3Ready;
    if (bd->Gl3Context != nullptr && bd->Gl3Context != cur)
    {
        ImGui_ImplOpenGL2_ResetGl3Handles(bd);
        bd->Gl3Attempted = false;
    }
    bd->Gl3Context = cur;
    bd->Gl3Attempted = true;

    if (!ImGui_ImplOpenGL2_LoadGl3Funcs(bd->Gl3))
        return false;

    static const char* kVsSrc =
        "#version 330 core\n"
        "layout(location = 0) in vec2 a_pos;\n"
        "layout(location = 1) in vec2 a_uv;\n"
        "layout(location = 2) in vec4 a_col;\n"
        "uniform vec4 u_scale_off;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_col;\n"
        "void main() {\n"
        "    v_uv = a_uv;\n"
        "    v_col = a_col;\n"
        "    gl_Position = vec4(a_pos * u_scale_off.xy + u_scale_off.zw, 0.0, 1.0);\n"
        "}\n";
    static const char* kFsSrc =
        "#version 330 core\n"
        "uniform sampler2D u_tex;\n"
        "in vec2 v_uv;\n"
        "in vec4 v_col;\n"
        "layout(location = 0) out vec4 o_color;\n"
        "void main() {\n"
        "    o_color = v_col * texture(u_tex, v_uv);\n"
        "}\n";

    auto compile = [&](GLenum stage, const char* src) -> GLuint {
        GLuint sh = bd->Gl3.createShader(stage);
        if (!sh) return 0;
        bd->Gl3.shaderSource(sh, 1, &src, nullptr);
        bd->Gl3.compileShader(sh);
        GLint ok = 0;
        bd->Gl3.getShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) { bd->Gl3.deleteShader(sh); return 0; }
        return sh;
    };

    GLuint vs = compile(GL_VERTEX_SHADER, kVsSrc);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFsSrc);
    if (!vs || !fs)
    {
        if (vs) bd->Gl3.deleteShader(vs);
        if (fs) bd->Gl3.deleteShader(fs);
        return false;
    }

    GLuint prog = bd->Gl3.createProgram();
    if (!prog) { bd->Gl3.deleteShader(vs); bd->Gl3.deleteShader(fs); return false; }
    bd->Gl3.attachShader(prog, vs);
    bd->Gl3.attachShader(prog, fs);
    bd->Gl3.linkProgram(prog);
    bd->Gl3.deleteShader(vs);
    bd->Gl3.deleteShader(fs);
    GLint linked = 0;
    bd->Gl3.getProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) { bd->Gl3.deleteProgram(prog); return false; }

    GLint locScaleOff = bd->Gl3.getUniformLocation(prog, "u_scale_off");
    GLint locTex = bd->Gl3.getUniformLocation(prog, "u_tex");
    if (locScaleOff < 0 || locTex < 0)
    {
        bd->Gl3.deleteProgram(prog);
        return false;
    }

    GLint savedProg = 0, savedVao = 0, savedAb = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &savedProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &savedVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &savedAb);

    bd->Gl3.useProgram(prog);
    bd->Gl3.uniform1i(locTex, 0);

    GLuint vao = 0, vbo = 0, ebo = 0;
    bd->Gl3.genVertexArrays(1, &vao);
    bd->Gl3.genBuffers(1, &vbo);
    bd->Gl3.genBuffers(1, &ebo);
    if (!vao || !vbo || !ebo)
    {
        if (vao) bd->Gl3.deleteVertexArrays(1, &vao);
        if (vbo) bd->Gl3.deleteBuffers(1, &vbo);
        if (ebo) bd->Gl3.deleteBuffers(1, &ebo);
        bd->Gl3.useProgram((GLuint)savedProg);
        bd->Gl3.deleteProgram(prog);
        return false;
    }

    bd->Gl3.bindVertexArray(vao);
    bd->Gl3.bindBuffer(GL_ARRAY_BUFFER, vbo);
    ImGui_ImplOpenGL2_InitRing(bd->Gl3, bd->Gl3VtxRing, GL_ARRAY_BUFFER, vbo, 131072, (int)sizeof(ImDrawVert));
    bd->Gl3.bindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    ImGui_ImplOpenGL2_InitRing(bd->Gl3, bd->Gl3IdxRing, GL_ELEMENT_ARRAY_BUFFER, ebo, 524288, (int)sizeof(ImDrawIdx));
    bd->Gl3.enableVertexAttribArray(0);
    bd->Gl3.vertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(ImDrawVert), (const void*)offsetof(ImDrawVert, pos));
    bd->Gl3.enableVertexAttribArray(1);
    bd->Gl3.vertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(ImDrawVert), (const void*)offsetof(ImDrawVert, uv));
    bd->Gl3.enableVertexAttribArray(2);
    bd->Gl3.vertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)sizeof(ImDrawVert), (const void*)offsetof(ImDrawVert, col));

    bd->Gl3.bindVertexArray((GLuint)savedVao);
    bd->Gl3.bindBuffer(GL_ARRAY_BUFFER, (GLuint)savedAb);
    bd->Gl3.useProgram((GLuint)savedProg);

    bd->Gl3Prog = prog;
    bd->Gl3LocScaleOff = locScaleOff;
    bd->Gl3Vao = vao;
    bd->Gl3Vbo = vbo;
    bd->Gl3Ebo = ebo;
    bd->Gl3Ready = true;
    return true;
#endif
}

// Backend data stored in io.BackendRendererUserData to allow support for multiple Dear ImGui contexts
// It is STRONGLY preferred that you use docking branch with multi-viewports (== single Dear ImGui context + multiple windows) instead of multiple Dear ImGui contexts.
static ImGui_ImplOpenGL2_Data* ImGui_ImplOpenGL2_GetBackendData()
{
    return ImGui::GetCurrentContext() ? (ImGui_ImplOpenGL2_Data*)ImGui::GetIO().BackendRendererUserData : nullptr;
}

// Functions
void    ImGui_ImplOpenGL2_NewFrame()
{
    ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData();
    IM_ASSERT(bd != nullptr && "Context or backend not initialized! Did you call ImGui_ImplOpenGL2_Init()?");
    IM_UNUSED(bd);
}

static void ImGui_ImplOpenGL2_SetupRenderState(ImDrawData* draw_data, int fb_width, int fb_height, bool push_matrices = true)
{
    // Setup render state: alpha-blending enabled, no face culling, no depth testing, scissor enabled, vertex/texcoord/color pointers, polygon fill.
    ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    //glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // In order to composite our output buffer we need to preserve alpha
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_COLOR_MATERIAL);
    glEnable(GL_SCISSOR_TEST);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glEnable(GL_TEXTURE_2D);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glShadeModel(GL_SMOOTH);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

    bd->UseTexParameterToSetSampler = false;
    bd->NextSampler = GL_LINEAR;

    // Setup viewport, orthographic projection matrix
    // Our visible imgui space lies from draw_data->DisplayPos (top left) to draw_data->DisplayPos+data_data->DisplaySize (bottom right). DisplayPos is (0,0) for single viewport apps.
    GL_CALL(glViewport(0, 0, (GLsizei)fb_width, (GLsizei)fb_height));
    glMatrixMode(GL_PROJECTION);
    if (push_matrices)
        glPushMatrix();
    glLoadIdentity();
    glOrtho(draw_data->DisplayPos.x, draw_data->DisplayPos.x + draw_data->DisplaySize.x, draw_data->DisplayPos.y + draw_data->DisplaySize.y, draw_data->DisplayPos.y, -1.0f, +1.0f);
    glMatrixMode(GL_MODELVIEW);
    if (push_matrices)
        glPushMatrix();
    glLoadIdentity();
}

// Draw callbacks
// - IMPORTANT: Using DrawCallback_SetSamplerLinear/DrawCallback_SetSamplerNearest will trash glTexParameteri() values for the texture!!
//   We cannot decently backup/restore that state because glGetTexParameteriv() is slow on many setups.
// - Using DrawCallback_SetSamplerFromTex will basically instruct the backend to use existing glTexParameteri() values without modifying anything, which is the initial state.
static void ImGui_ImplOpenGL2_DrawCallback_ResetRenderState(const ImDrawList*, const ImDrawCmd*)  {} // Intentionally empty. Used as an identifier for rendering loop to call its code. Simpler to implement this way.
static void ImGui_ImplOpenGL2_DrawCallback_SetSamplerLinear(const ImDrawList*, const ImDrawCmd*)  { ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData(); bd->UseTexParameterToSetSampler = true; bd->NextSampler = GL_LINEAR; }
static void ImGui_ImplOpenGL2_DrawCallback_SetSamplerNearest(const ImDrawList*, const ImDrawCmd*) { ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData(); bd->UseTexParameterToSetSampler = true; bd->NextSampler = GL_NEAREST; }
static void ImGui_ImplOpenGL2_DrawCallback_SetSamplerFromTex(const ImDrawList*, const ImDrawCmd*) { ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData(); bd->UseTexParameterToSetSampler = false; }

static void ImGui_ImplOpenGL2_RenderDrawDataGl3(ImGui_ImplOpenGL2_Data* bd, ImDrawData* draw_data, int fb_width, int fb_height, int total_vtx, int total_idx, int non_empty_lists)
{
    ImGui_ImplOpenGL2_Gl3Funcs& gl3 = bd->Gl3;
    ImGuiGl3PassBridge& br = bd->Bridge;
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    const ImDrawCallback reset_cb = platform_io.DrawCallback_ResetRenderState;

    const bool has_scoped_pass = (br.scopedPassCtx != nullptr && br.ensureCapturedFn != nullptr);
    if (has_scoped_pass)
        br.ensureCapturedFn(br.scopedPassCtx);

    // Surgical GL3 state save ONLY when invoked standalone (outside ScopedGlPass).
    GLint last_program = 0, last_vao = 0, last_active_tex = GL_TEXTURE0, last_tex0 = 0, last_sampler0 = 0;
    GLint last_viewport[4] = {}, last_scissor_box[4] = {};
    GLint last_blend_src_rgb = GL_SRC_ALPHA, last_blend_dst_rgb = GL_ONE_MINUS_SRC_ALPHA;
    GLint last_blend_src_a = GL_ONE, last_blend_dst_a = GL_ONE_MINUS_SRC_ALPHA;
    GLint last_blend_eq_rgb = GL_FUNC_ADD, last_blend_eq_a = GL_FUNC_ADD;
    bool last_blend = false, last_cull = false, last_depth = false, last_stencil = false, last_scissor = false, last_srgb = false;
    bool last_alpha_test = false, last_logic_op = false;
    bool saved_prog_state = false;

    if (!has_scoped_pass)
    {
        glGetIntegerv(GL_CURRENT_PROGRAM, &last_program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &last_vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &last_active_tex);
        if (last_active_tex != GL_TEXTURE0)
            gl3.activeTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_tex0);
        glGetIntegerv(GL_VIEWPORT, last_viewport);
        last_scissor = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
        if (last_scissor)
            glGetIntegerv(GL_SCISSOR_BOX, last_scissor_box);
        glGetIntegerv(GL_BLEND_SRC_RGB, &last_blend_src_rgb);
        glGetIntegerv(GL_BLEND_DST_RGB, &last_blend_dst_rgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &last_blend_src_a);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &last_blend_dst_a);
        if (last_program != 0)
        {
            saved_prog_state = true;
            if (gl3.bindSampler)
            {
                glGetIntegerv(GL_SAMPLER_BINDING, &last_sampler0);
                if (last_sampler0 != 0)
                    gl3.bindSampler(0, 0);
            }
            glGetIntegerv(GL_BLEND_EQUATION_RGB, &last_blend_eq_rgb);
            glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &last_blend_eq_a);
            if (last_blend_eq_rgb != GL_FUNC_ADD || last_blend_eq_a != GL_FUNC_ADD)
                gl3.blendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        }
        last_blend = glIsEnabled(GL_BLEND) == GL_TRUE;
        last_cull = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
        last_depth = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
        last_stencil = glIsEnabled(GL_STENCIL_TEST) == GL_TRUE;
        last_srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB) == GL_TRUE;
        last_alpha_test = glIsEnabled(GL_ALPHA_TEST) == GL_TRUE;
        last_logic_op = glIsEnabled(GL_COLOR_LOGIC_OP) == GL_TRUE;

        if (!last_blend) glEnable(GL_BLEND);
        if (last_blend_src_rgb != GL_SRC_ALPHA || last_blend_dst_rgb != GL_ONE_MINUS_SRC_ALPHA ||
            last_blend_src_a != GL_ONE || last_blend_dst_a != GL_ONE_MINUS_SRC_ALPHA)
            gl3.blendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        if (last_cull) glDisable(GL_CULL_FACE);
        if (last_depth) glDisable(GL_DEPTH_TEST);
        if (last_stencil) glDisable(GL_STENCIL_TEST);
        if (last_srgb) glDisable(GL_FRAMEBUFFER_SRGB);
        if (last_alpha_test) glDisable(GL_ALPHA_TEST);
        if (last_logic_op) glDisable(GL_COLOR_LOGIC_OP);
        if (!last_scissor) glEnable(GL_SCISSOR_TEST);

        br.activeProgram = (unsigned int)last_program;
        br.activeVao = (unsigned int)last_vao;
        br.activeTex0 = (unsigned int)last_tex0;
        br.blendEnabled = 1;
        br.premulBlendSet = true;
        br.scissorEnabled = 1;
        if (last_scissor)
        {
            br.scissorBox[0] = last_scissor_box[0];
            br.scissorBox[1] = last_scissor_box[1];
            br.scissorBox[2] = last_scissor_box[2];
            br.scissorBox[3] = last_scissor_box[3];
        }
        else
        {
            br.scissorBox[2] = -1;
        }
        br.viewport[0] = last_viewport[0];
        br.viewport[1] = last_viewport[1];
        br.viewport[2] = last_viewport[2];
        br.viewport[3] = last_viewport[3];
        br.viewportValid = true;
        br.drawFboValid = false;
    }

    // Save/publish nested pass bridge fields (supports WorldPanel's nested RenderDrawData(&menu) cleanly).
    const int prev_fbW = br.fbW, prev_fbH = br.fbH, prev_vpX = br.vpX, prev_vpY = br.vpY;
    const float prev_dx = br.dispPosX, prev_dy = br.dispPosY, prev_sx = br.scaleX, prev_sy = br.scaleY;
    const ImDrawData* prev_dd = br.activeDrawData;
    const bool prev_gl3Active = br.gl3Active;

    br.fbW = fb_width;
    br.fbH = fb_height;
    br.vpX = 0;
    br.vpY = 0;
    br.dispPosX = draw_data->DisplayPos.x;
    br.dispPosY = draw_data->DisplayPos.y;
    br.scaleX = draw_data->FramebufferScale.x;
    br.scaleY = draw_data->FramebufferScale.y;
    br.activeDrawData = draw_data;
    br.gl3Active = true;
    br.imguiStateDirty = false;

    bd->UseTexParameterToSetSampler = false;
    bd->NextSampler = GL_LINEAR;

    if (!br.viewportValid || br.viewport[0] != 0 || br.viewport[1] != 0 ||
        br.viewport[2] != fb_width || br.viewport[3] != fb_height)
    {
        GL_CALL(glViewport(0, 0, (GLsizei)fb_width, (GLsizei)fb_height));
        br.viewport[0] = 0;
        br.viewport[1] = 0;
        br.viewport[2] = fb_width;
        br.viewport[3] = fb_height;
        br.viewportValid = true;
    }

    // Single-upload orphaned streaming VBO + EBO for all draw lists in this draw_data.
    const int list_count = draw_data->CmdLists.Size;
    int stack_base_vtx[64];
    int stack_base_idx[64];
    int* base_vtx = stack_base_vtx;
    int* base_idx = stack_base_idx;
    if (list_count > 64)
    {
        base_vtx = (int*)IM_ALLOC((size_t)list_count * sizeof(int));
        base_idx = (int*)IM_ALLOC((size_t)list_count * sizeof(int));
    }

    const float disp_w = draw_data->DisplaySize.x;
    const float disp_h = draw_data->DisplaySize.y;
    const float scale_x = 2.0f / disp_w;
    const float scale_y = -2.0f / disp_h;
    const float off_x = -1.0f - draw_data->DisplayPos.x * scale_x;
    const float off_y =  1.0f - draw_data->DisplayPos.y * scale_y;

    bool imgui_prog_bound = false;
    bool imgui_vao_bound = false;
    bool scale_uploaded = false;

    if (total_vtx > 0 && total_idx > 0)
    {
        const ptrdiff_t vtx_bytes = (ptrdiff_t)total_vtx * (ptrdiff_t)sizeof(ImDrawVert);
        const ptrdiff_t idx_bytes = (ptrdiff_t)total_idx * (ptrdiff_t)sizeof(ImDrawIdx);

        if (bd->Gl3VtxRing.persistent && bd->Gl3IdxRing.persistent &&
            total_vtx <= bd->Gl3VtxRing.quarterElems && total_idx <= bd->Gl3IdxRing.quarterElems)
        {
            // Zero-GL-call persistent coherent mapped streaming ring: pure single-pass memcpy.
            const int start_vtx = ImGui_ImplOpenGL2_ReservePersistent(gl3, bd->Gl3VtxRing, total_vtx, 1);
            const int start_idx = ImGui_ImplOpenGL2_ReservePersistent(gl3, bd->Gl3IdxRing, total_idx, 2);
            ImDrawVert* dst_vtx = (ImDrawVert*)bd->Gl3VtxRing.mapped + start_vtx;
            ImDrawIdx* dst_idx = (ImDrawIdx*)bd->Gl3IdxRing.mapped + start_idx;
            int cur_vtx = 0;
            int cur_idx = 0;
            for (int li = 0; li < list_count; ++li)
            {
                const ImDrawList* dl = draw_data->CmdLists[li];
                base_vtx[li] = start_vtx + cur_vtx;
                base_idx[li] = start_idx + cur_idx;
                if (dl->CmdBuffer.Size > 0 && dl->VtxBuffer.Size > 0 && dl->IdxBuffer.Size > 0)
                {
                    memcpy(dst_vtx + cur_vtx, dl->VtxBuffer.Data, (size_t)dl->VtxBuffer.Size * sizeof(ImDrawVert));
                    memcpy(dst_idx + cur_idx, dl->IdxBuffer.Data, (size_t)dl->IdxBuffer.Size * sizeof(ImDrawIdx));
                    cur_vtx += dl->VtxBuffer.Size;
                    cur_idx += dl->IdxBuffer.Size;
                }
            }
        }
        else if (bd->Gl3VtxRing.unsyncRing && bd->Gl3IdxRing.unsyncRing &&
                 total_vtx <= bd->Gl3VtxRing.totalElems && total_idx <= bd->Gl3IdxRing.totalElems)
        {
            // Pre-GL4.4 fixed-size ring with UNSYNCHRONIZED range map (orphan only on ring wrap).
            GLint saved_ab = 0;
            glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &saved_ab);
            if (br.activeVao != bd->Gl3Vao)
            {
                gl3.bindVertexArray(bd->Gl3Vao);
                br.activeVao = bd->Gl3Vao;
            }
            imgui_vao_bound = true;
            gl3.bindBuffer(GL_ARRAY_BUFFER, bd->Gl3Vbo);
            const int start_vtx = ImGui_ImplOpenGL2_ReserveUnsync(gl3, bd->Gl3VtxRing, GL_ARRAY_BUFFER, total_vtx, 1);
            const int start_idx = ImGui_ImplOpenGL2_ReserveUnsync(gl3, bd->Gl3IdxRing, GL_ELEMENT_ARRAY_BUFFER, total_idx, 2);
            void* pv = gl3.mapBufferRange(GL_ARRAY_BUFFER, (ptrdiff_t)start_vtx * (ptrdiff_t)sizeof(ImDrawVert),
                                          vtx_bytes, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
            void* pi = gl3.mapBufferRange(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)start_idx * (ptrdiff_t)sizeof(ImDrawIdx),
                                          idx_bytes, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
            if (pv && pi)
            {
                ImDrawVert* dst_vtx = (ImDrawVert*)pv;
                ImDrawIdx* dst_idx = (ImDrawIdx*)pi;
                int cur_vtx = 0;
                int cur_idx = 0;
                for (int li = 0; li < list_count; ++li)
                {
                    const ImDrawList* dl = draw_data->CmdLists[li];
                    base_vtx[li] = start_vtx + cur_vtx;
                    base_idx[li] = start_idx + cur_idx;
                    if (dl->CmdBuffer.Size > 0 && dl->VtxBuffer.Size > 0 && dl->IdxBuffer.Size > 0)
                    {
                        memcpy(dst_vtx + cur_vtx, dl->VtxBuffer.Data, (size_t)dl->VtxBuffer.Size * sizeof(ImDrawVert));
                        memcpy(dst_idx + cur_idx, dl->IdxBuffer.Data, (size_t)dl->IdxBuffer.Size * sizeof(ImDrawIdx));
                        cur_vtx += dl->VtxBuffer.Size;
                        cur_idx += dl->IdxBuffer.Size;
                    }
                }
                gl3.unmapBuffer(GL_ARRAY_BUFFER);
                gl3.unmapBuffer(GL_ELEMENT_ARRAY_BUFFER);
            }
            else
            {
                if (pv) gl3.unmapBuffer(GL_ARRAY_BUFFER);
                if (pi) gl3.unmapBuffer(GL_ELEMENT_ARRAY_BUFFER);
                for (int li = 0; li < list_count; ++li) { base_vtx[li] = 0; base_idx[li] = 0; }
            }
            gl3.bindBuffer(GL_ARRAY_BUFFER, (GLuint)saved_ab);
        }
        else if (!bd->Gl3VtxRing.persistent && !bd->Gl3IdxRing.persistent)
        {
            GLint saved_ab = 0;
            glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &saved_ab);
            if (br.activeVao != bd->Gl3Vao)
            {
                gl3.bindVertexArray(bd->Gl3Vao);
                br.activeVao = bd->Gl3Vao;
            }
            imgui_vao_bound = true;
            gl3.bindBuffer(GL_ARRAY_BUFFER, bd->Gl3Vbo);

            if (non_empty_lists == 1)
            {
                bool uploaded = false;
                for (int li = 0; li < list_count; ++li)
                {
                    const ImDrawList* dl = draw_data->CmdLists[li];
                    base_vtx[li] = 0;
                    base_idx[li] = 0;
                    if (!uploaded && dl->CmdBuffer.Size > 0 && dl->VtxBuffer.Size > 0 && dl->IdxBuffer.Size > 0)
                    {
                        gl3.bufferData(GL_ARRAY_BUFFER, vtx_bytes, dl->VtxBuffer.Data, GL_STREAM_DRAW);
                        gl3.bufferData(GL_ELEMENT_ARRAY_BUFFER, idx_bytes, dl->IdxBuffer.Data, GL_STREAM_DRAW);
                        uploaded = true;
                    }
                }
            }
            else
            {
                if (total_vtx > bd->Gl3CpuVtxCap)
                {
                    int new_cap = bd->Gl3CpuVtxCap > 0 ? bd->Gl3CpuVtxCap : 8192;
                    while (new_cap < total_vtx) new_cap *= 2;
                    IM_FREE(bd->Gl3CpuVtx);
                    bd->Gl3CpuVtx = (ImDrawVert*)IM_ALLOC((size_t)new_cap * sizeof(ImDrawVert));
                    bd->Gl3CpuVtxCap = new_cap;
                }
                if (total_idx > bd->Gl3CpuIdxCap)
                {
                    int new_cap = bd->Gl3CpuIdxCap > 0 ? bd->Gl3CpuIdxCap : 16384;
                    while (new_cap < total_idx) new_cap *= 2;
                    IM_FREE(bd->Gl3CpuIdx);
                    bd->Gl3CpuIdx = (ImDrawIdx*)IM_ALLOC((size_t)new_cap * sizeof(ImDrawIdx));
                    bd->Gl3CpuIdxCap = new_cap;
                }

                int cur_vtx = 0;
                int cur_idx = 0;
                for (int li = 0; li < list_count; ++li)
                {
                    const ImDrawList* dl = draw_data->CmdLists[li];
                    base_vtx[li] = cur_vtx;
                    base_idx[li] = cur_idx;
                    if (dl->CmdBuffer.Size > 0 && dl->VtxBuffer.Size > 0 && dl->IdxBuffer.Size > 0)
                    {
                        memcpy(bd->Gl3CpuVtx + cur_vtx, dl->VtxBuffer.Data, (size_t)dl->VtxBuffer.Size * sizeof(ImDrawVert));
                        memcpy(bd->Gl3CpuIdx + cur_idx, dl->IdxBuffer.Data, (size_t)dl->IdxBuffer.Size * sizeof(ImDrawIdx));
                        cur_vtx += dl->VtxBuffer.Size;
                        cur_idx += dl->IdxBuffer.Size;
                    }
                }
                gl3.bufferData(GL_ARRAY_BUFFER, vtx_bytes, bd->Gl3CpuVtx, GL_STREAM_DRAW);
                gl3.bufferData(GL_ELEMENT_ARRAY_BUFFER, idx_bytes, bd->Gl3CpuIdx, GL_STREAM_DRAW);
            }
            gl3.bindBuffer(GL_ARRAY_BUFFER, (GLuint)saved_ab);
        }
        else
        {
            // Persistent ring overflow guard (absurd >65K verts/frame): drain all fences and copy from offset 0 if fits.
            for (int q = 0; q < 4; ++q)
            {
                if (bd->Gl3VtxRing.fences[q]) { gl3.clientWaitSync(bd->Gl3VtxRing.fences[q], GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ULL); gl3.deleteSync(bd->Gl3VtxRing.fences[q]); bd->Gl3VtxRing.fences[q] = nullptr; }
                if (bd->Gl3IdxRing.fences[q]) { gl3.clientWaitSync(bd->Gl3IdxRing.fences[q], GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ULL); gl3.deleteSync(bd->Gl3IdxRing.fences[q]); bd->Gl3IdxRing.fences[q] = nullptr; }
            }
            bd->Gl3VtxRing.curQuarter = 0; bd->Gl3VtxRing.cursorElem = 0;
            bd->Gl3IdxRing.curQuarter = 0; bd->Gl3IdxRing.cursorElem = 0;
            if (bd->Gl3VtxRing.mapped && bd->Gl3IdxRing.mapped &&
                total_vtx <= bd->Gl3VtxRing.totalElems && total_idx <= bd->Gl3IdxRing.totalElems)
            {
                ImDrawVert* dst_vtx = (ImDrawVert*)bd->Gl3VtxRing.mapped;
                ImDrawIdx* dst_idx = (ImDrawIdx*)bd->Gl3IdxRing.mapped;
                int cur_vtx = 0, cur_idx = 0;
                for (int li = 0; li < list_count; ++li)
                {
                    const ImDrawList* dl = draw_data->CmdLists[li];
                    base_vtx[li] = cur_vtx;
                    base_idx[li] = cur_idx;
                    if (dl->CmdBuffer.Size > 0 && dl->VtxBuffer.Size > 0 && dl->IdxBuffer.Size > 0)
                    {
                        memcpy(dst_vtx + cur_vtx, dl->VtxBuffer.Data, (size_t)dl->VtxBuffer.Size * sizeof(ImDrawVert));
                        memcpy(dst_idx + cur_idx, dl->IdxBuffer.Data, (size_t)dl->IdxBuffer.Size * sizeof(ImDrawIdx));
                        cur_vtx += dl->VtxBuffer.Size;
                        cur_idx += dl->IdxBuffer.Size;
                    }
                }
                bd->Gl3VtxRing.cursorElem = total_vtx;
                bd->Gl3IdxRing.cursorElem = (total_idx + 1) & ~1;
            }
            else
            {
                for (int li = 0; li < list_count; ++li) { base_vtx[li] = 0; base_idx[li] = 0; }
            }
        }
    }
    else
    {
        for (int li = 0; li < list_count; ++li)
        {
            base_vtx[li] = 0;
            base_idx[li] = 0;
        }
    }

    ImVec2 clip_off = draw_data->DisplayPos;
    ImVec2 clip_scale = draw_data->FramebufferScale;
    const GLenum idx_type = sizeof(ImDrawIdx) == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

    auto ensureImguiGl3State = [&]() {
        if (br.imguiStateDirty)
        {
            imgui_prog_bound = (br.activeProgram == bd->Gl3Prog);
            imgui_vao_bound = (br.activeVao == bd->Gl3Vao);
            br.imguiStateDirty = false;
        }
        if (!imgui_prog_bound)
        {
            gl3.useProgram(bd->Gl3Prog);
            br.activeProgram = bd->Gl3Prog;
            imgui_prog_bound = true;
            if (!scale_uploaded)
            {
                gl3.uniform4f(bd->Gl3LocScaleOff, scale_x, scale_y, off_x, off_y);
                scale_uploaded = true;
            }
        }
        else if (!scale_uploaded)
        {
            gl3.uniform4f(bd->Gl3LocScaleOff, scale_x, scale_y, off_x, off_y);
            scale_uploaded = true;
        }
        if (!imgui_vao_bound)
        {
            gl3.bindVertexArray(bd->Gl3Vao);
            br.activeVao = bd->Gl3Vao;
            imgui_vao_bound = true;
        }
        if (br.blendEnabled != 1)
        {
            glEnable(GL_BLEND);
            br.blendEnabled = 1;
        }
        if (!br.premulBlendSet)
        {
            gl3.blendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            br.premulBlendSet = true;
        }
        if (br.scissorEnabled != 1)
        {
            glEnable(GL_SCISSOR_TEST);
            br.scissorEnabled = 1;
        }
    };

    for (int li = 0; li < list_count; ++li)
    {
        const ImDrawList* draw_list = draw_data->CmdLists[li];
        const int cmd_count = draw_list->CmdBuffer.Size;
        if (cmd_count == 0)
            continue;
        const int list_vtx_base = base_vtx[li];
        const int list_idx_base = base_idx[li];

        for (int cmd_i = 0; cmd_i < cmd_count; ++cmd_i)
        {
            const ImDrawCmd* pcmd = &draw_list->CmdBuffer[cmd_i];
            if (pcmd->UserCallback)
            {
                if (pcmd->UserCallback == ImGui_ImplOpenGL2_DrawCallback_ResetRenderState)
                {
                    glViewport(0, 0, (GLsizei)fb_width, (GLsizei)fb_height);
                    br.viewport[0] = 0;
                    br.viewport[1] = 0;
                    br.viewport[2] = fb_width;
                    br.viewport[3] = fb_height;
                    br.viewportValid = true;
                    br.activeProgram = 0xFFFFFFFFu;
                    br.activeVao = 0xFFFFFFFFu;
                    br.activeTex0 = 0xFFFFFFFFu;
                    br.blendEnabled = -1;
                    br.premulBlendSet = false;
                    br.scissorEnabled = -1;
                    br.scissorBox[2] = -1;
                    br.imguiStateDirty = true;
                    bd->UseTexParameterToSetSampler = false;
                    bd->NextSampler = GL_LINEAR;
                }
                else if (reset_cb != nullptr && pcmd->UserCallback == reset_cb &&
                         reset_cb != ImGui_ImplOpenGL2_DrawCallback_ResetRenderState)
                {
                    // Registered no-op reset callback (e.g. RhidenGlBackend::resetRenderStateNoOp): skip with 0 state churn.
                    continue;
                }
                else
                {
                    pcmd->UserCallback(draw_list, pcmd);
                }
            }
            else
            {
                if (pcmd->ElemCount == 0)
                    continue;

                ImVec2 clip_min((pcmd->ClipRect.x - clip_off.x) * clip_scale.x, (pcmd->ClipRect.y - clip_off.y) * clip_scale.y);
                ImVec2 clip_max((pcmd->ClipRect.z - clip_off.x) * clip_scale.x, (pcmd->ClipRect.w - clip_off.y) * clip_scale.y);
                if (clip_max.x <= clip_min.x || clip_max.y <= clip_min.y)
                    continue;

                ensureImguiGl3State();

                const int sc_x = (int)clip_min.x;
                const int sc_y = fb_height - (int)clip_max.y;
                const int sc_w = (int)clip_max.x - (int)clip_min.x;
                const int sc_h = (int)clip_max.y - (int)clip_min.y;
                if (br.scissorBox[0] != sc_x || br.scissorBox[1] != sc_y || br.scissorBox[2] != sc_w || br.scissorBox[3] != sc_h)
                {
                    glScissor(sc_x, sc_y, sc_w, sc_h);
                    br.scissorBox[0] = sc_x;
                    br.scissorBox[1] = sc_y;
                    br.scissorBox[2] = sc_w;
                    br.scissorBox[3] = sc_h;
                }

                GLuint pcmd_texture = (GLuint)(intptr_t)pcmd->GetTexID();
                if (br.activeTex0 != pcmd_texture)
                {
                    glBindTexture(GL_TEXTURE_2D, pcmd_texture);
                    br.activeTex0 = pcmd_texture;
                }

                if (bd->UseTexParameterToSetSampler)
                {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, bd->NextSampler);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, bd->NextSampler);
                }

                const uintptr_t idx_offset_bytes = (uintptr_t)(list_idx_base + (int)pcmd->IdxOffset) * sizeof(ImDrawIdx);
                gl3.drawElementsBaseVertex(GL_TRIANGLES, (GLsizei)pcmd->ElemCount, idx_type,
                                           (const void*)idx_offset_bytes, list_vtx_base + (GLint)pcmd->VtxOffset);
            }
        }
    }

    if (list_count > 64)
    {
        IM_FREE(base_vtx);
        IM_FREE(base_idx);
    }

    // Restore nested bridge context.
    br.fbW = prev_fbW;
    br.fbH = prev_fbH;
    br.vpX = prev_vpX;
    br.vpY = prev_vpY;
    br.dispPosX = prev_dx;
    br.dispPosY = prev_dy;
    br.scaleX = prev_sx;
    br.scaleY = prev_sy;
    br.activeDrawData = prev_dd;
    br.gl3Active = prev_gl3Active;

    // Standalone exit restore (when not wrapped in ScopedGlPass).
    if (!has_scoped_pass)
    {
        if (br.activeProgram != (unsigned int)last_program)
            gl3.useProgram((GLuint)last_program);
        if (br.activeVao != (unsigned int)last_vao)
            gl3.bindVertexArray((GLuint)last_vao);
        if (br.activeTex0 != (unsigned int)last_tex0)
            glBindTexture(GL_TEXTURE_2D, (GLuint)last_tex0);
        if (saved_prog_state && gl3.bindSampler && last_sampler0 != 0)
            gl3.bindSampler(0, (GLuint)last_sampler0);
        if (last_active_tex != GL_TEXTURE0)
            gl3.activeTexture((GLenum)last_active_tex);
        if (!br.viewportValid || br.viewport[0] != last_viewport[0] || br.viewport[1] != last_viewport[1] ||
            br.viewport[2] != last_viewport[2] || br.viewport[3] != last_viewport[3])
            glViewport(last_viewport[0], last_viewport[1], (GLsizei)last_viewport[2], (GLsizei)last_viewport[3]);
        if (last_scissor && (br.scissorBox[0] != last_scissor_box[0] || br.scissorBox[1] != last_scissor_box[1] ||
            br.scissorBox[2] != last_scissor_box[2] || br.scissorBox[3] != last_scissor_box[3]))
            glScissor(last_scissor_box[0], last_scissor_box[1], (GLsizei)last_scissor_box[2], (GLsizei)last_scissor_box[3]);
        if (saved_prog_state && (last_blend_eq_rgb != GL_FUNC_ADD || last_blend_eq_a != GL_FUNC_ADD))
            gl3.blendEquationSeparate((GLenum)last_blend_eq_rgb, (GLenum)last_blend_eq_a);
        if (!br.premulBlendSet || last_blend_src_rgb != GL_SRC_ALPHA || last_blend_dst_rgb != GL_ONE_MINUS_SRC_ALPHA ||
            last_blend_src_a != GL_ONE || last_blend_dst_a != GL_ONE_MINUS_SRC_ALPHA)
            gl3.blendFuncSeparate((GLenum)last_blend_src_rgb, (GLenum)last_blend_dst_rgb, (GLenum)last_blend_src_a, (GLenum)last_blend_dst_a);
        if ((br.blendEnabled == 1) != last_blend) { if (last_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND); }
        if ((br.scissorEnabled == 1) != last_scissor) { if (last_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST); }
        if (last_cull) glEnable(GL_CULL_FACE);
        if (last_depth) glEnable(GL_DEPTH_TEST);
        if (last_stencil) glEnable(GL_STENCIL_TEST);
        if (last_srgb) glEnable(GL_FRAMEBUFFER_SRGB);
        if (last_alpha_test) glEnable(GL_ALPHA_TEST);
        if (last_logic_op) glEnable(GL_COLOR_LOGIC_OP);

        br.activeProgram = (unsigned int)last_program;
        br.activeVao = (unsigned int)last_vao;
        br.activeTex0 = (unsigned int)last_tex0;
        br.blendEnabled = last_blend ? 1 : 0;
        br.premulBlendSet = false;
        br.scissorEnabled = last_scissor ? 1 : 0;
        if (last_scissor)
            for (int i = 0; i < 4; ++i) br.scissorBox[i] = last_scissor_box[i];
        else
            br.scissorBox[2] = -1;
        br.viewportValid = false;
        br.drawFboValid = false;
        br.imguiStateDirty = true;
    }
}

// OpenGL2 Render function (accelerates automatically via GL3.30 streaming VBO/EBO when available,
// with zero-work empty-frame fast exit and full legacy GL2 fallback).
void ImGui_ImplOpenGL2_RenderDrawData(ImDrawData* draw_data)
{
    // Avoid rendering when minimized, scale coordinates for retina displays (screen coordinates != framebuffer coordinates)
    ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData();
    int fb_width = (int)(draw_data->DisplaySize.x * draw_data->FramebufferScale.x + 0.5f);
    int fb_height = (int)(draw_data->DisplaySize.y * draw_data->FramebufferScale.y + 0.5f);
    if (fb_width <= 0 || fb_height <= 0)
        return;

    // Catch up with texture updates. Most of the times, the list will have 1 element with an OK status, aka nothing to do.
    // (This almost always points to ImGui::GetPlatformIO().Textures[] but is part of ImDrawData to allow overriding or disabling texture updates).
    if (draw_data->Textures != nullptr)
        for (ImTextureData* tex : *draw_data->Textures)
            if (tex->Status != ImTextureStatus_OK)
                ImGui_ImplOpenGL2_UpdateTexture(tex);

    // Zero-work empty-frame fast path (0 GL calls when there are no drawable elements and no user callbacks).
    int total_vtx = 0;
    int total_idx = 0;
    int non_empty_lists = 0;
    bool has_work = false;
    for (int li = 0; li < draw_data->CmdLists.Size; ++li)
    {
        const ImDrawList* dl = draw_data->CmdLists[li];
        if (dl->CmdBuffer.Size == 0)
            continue;
        if (dl->VtxBuffer.Size > 0 && dl->IdxBuffer.Size > 0)
        {
            total_vtx += dl->VtxBuffer.Size;
            total_idx += dl->IdxBuffer.Size;
            ++non_empty_lists;
        }
        if (!has_work)
        {
            for (int ci = 0; ci < dl->CmdBuffer.Size; ++ci)
            {
                const ImDrawCmd& c = dl->CmdBuffer[ci];
                if (c.ElemCount > 0 || c.UserCallback != nullptr)
                {
                    has_work = true;
                    break;
                }
            }
        }
    }
    if (!has_work)
        return;

    // Prefer GL3.30 streaming VBO/EBO pipeline (eliminates GL2 client-array memcpys, glPushAttrib, and GL2<->GL3 flushes).
    if (ImGui_ImplOpenGL2_EnsureGl3Objects(bd))
    {
        ImGui_ImplOpenGL2_RenderDrawDataGl3(bd, draw_data, fb_width, fb_height, total_vtx, total_idx, non_empty_lists);
        return;
    }

    // Legacy GL2 fallback (only when GL 3.30 is unavailable).
    if (bd->Bridge.scopedPassCtx != nullptr && bd->Bridge.ensureCapturedFn != nullptr)
        bd->Bridge.ensureCapturedFn(bd->Bridge.scopedPassCtx);

    // Backup GL state
    GLint last_texture; glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_texture);
    GLint last_polygon_mode[2]; glGetIntegerv(GL_POLYGON_MODE, last_polygon_mode);
    GLint last_viewport[4]; glGetIntegerv(GL_VIEWPORT, last_viewport);
    GLint last_scissor_box[4]; glGetIntegerv(GL_SCISSOR_BOX, last_scissor_box);
    GLint last_shade_model; glGetIntegerv(GL_SHADE_MODEL, &last_shade_model);
    GLint last_tex_env_mode; glGetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &last_tex_env_mode);
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_TRANSFORM_BIT);

    // Setup desired GL state
    ImGui_ImplOpenGL2_SetupRenderState(draw_data, fb_width, fb_height);

    // Will project scissor/clipping rectangles into framebuffer space
    ImVec2 clip_off = draw_data->DisplayPos;         // (0,0) unless using multi-viewports
    ImVec2 clip_scale = draw_data->FramebufferScale; // (1,1) unless using retina display which are often (2,2)

    // Render command lists
    bool scissor_valid = false;
    int last_sc_x = 0, last_sc_y = 0, last_sc_w = 0, last_sc_h = 0;
    bool tex_valid = false;
    GLuint last_tex_bound = 0;

    for (const ImDrawList* draw_list : draw_data->CmdLists)
    {
        if (draw_list->CmdBuffer.Size == 0)
            continue;
        const ImDrawVert* vtx_buffer = draw_list->VtxBuffer.Data;
        const ImDrawIdx* idx_buffer = draw_list->IdxBuffer.Data;
        unsigned int last_vtx_offset = 0xFFFFFFFFu;
        auto bindVtxOffset = [&](unsigned int vtx_off) {
            if (draw_list->VtxBuffer.Size > 0 && vtx_off != last_vtx_offset)
            {
                const ImDrawVert* vb = vtx_buffer + vtx_off;
                glVertexPointer(2, GL_FLOAT, sizeof(ImDrawVert), (const GLvoid*)((const char*)vb + offsetof(ImDrawVert, pos)));
                glTexCoordPointer(2, GL_FLOAT, sizeof(ImDrawVert), (const GLvoid*)((const char*)vb + offsetof(ImDrawVert, uv)));
                glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(ImDrawVert), (const GLvoid*)((const char*)vb + offsetof(ImDrawVert, col)));
                last_vtx_offset = vtx_off;
            }
        };

        for (int cmd_i = 0; cmd_i < draw_list->CmdBuffer.Size; cmd_i++)
        {
            const ImDrawCmd* pcmd = &draw_list->CmdBuffer[cmd_i];
            if (pcmd->UserCallback)
            {
                // User callback, registered via ImDrawList::AddCallback()
                if (pcmd->UserCallback == ImGui_ImplOpenGL2_DrawCallback_ResetRenderState)
                    ImGui_ImplOpenGL2_SetupRenderState(draw_data, fb_width, fb_height, false);
                else
                    pcmd->UserCallback(draw_list, pcmd);
                scissor_valid = false;
                tex_valid = false;
                last_vtx_offset = 0xFFFFFFFFu;
            }
            else
            {
                if (pcmd->ElemCount == 0)
                    continue;

                // Project scissor/clipping rectangles into framebuffer space
                ImVec2 clip_min((pcmd->ClipRect.x - clip_off.x) * clip_scale.x, (pcmd->ClipRect.y - clip_off.y) * clip_scale.y);
                ImVec2 clip_max((pcmd->ClipRect.z - clip_off.x) * clip_scale.x, (pcmd->ClipRect.w - clip_off.y) * clip_scale.y);
                if (clip_max.x <= clip_min.x || clip_max.y <= clip_min.y)
                    continue;

                bindVtxOffset(pcmd->VtxOffset);

                // Apply scissor/clipping rectangle (Y is inverted in OpenGL)
                const int sc_x = (int)clip_min.x;
                const int sc_y = fb_height - (int)clip_max.y;
                const int sc_w = (int)clip_max.x - (int)clip_min.x;
                const int sc_h = (int)clip_max.y - (int)clip_min.y;
                if (!scissor_valid || sc_x != last_sc_x || sc_y != last_sc_y || sc_w != last_sc_w || sc_h != last_sc_h)
                {
                    glScissor(sc_x, sc_y, sc_w, sc_h);
                    last_sc_x = sc_x; last_sc_y = sc_y; last_sc_w = sc_w; last_sc_h = sc_h;
                    scissor_valid = true;
                }

                // Bind texture, Draw
                GLuint pcmd_texture = (GLuint)(intptr_t)pcmd->GetTexID();
                if (!tex_valid || pcmd_texture != last_tex_bound)
                {
                    glBindTexture(GL_TEXTURE_2D, pcmd_texture);
                    last_tex_bound = pcmd_texture;
                    tex_valid = true;
                }

                // Emulate sampler change (even though it is technically part of texture data)
                // As a sort of hack/workaround, we only start writing using glTextParameter() if sampler is ever changed explicitly.
                if (bd->UseTexParameterToSetSampler)
                {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, bd->NextSampler);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, bd->NextSampler);
                }

                glDrawElements(GL_TRIANGLES, (GLsizei)pcmd->ElemCount, sizeof(ImDrawIdx) == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT, idx_buffer + pcmd->IdxOffset);
            }
        }
    }

    // Restore modified GL state
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindTexture(GL_TEXTURE_2D, (GLuint)last_texture);
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glPopAttrib();
    glPolygonMode(GL_FRONT, (GLenum)last_polygon_mode[0]); glPolygonMode(GL_BACK, (GLenum)last_polygon_mode[1]);
    glViewport(last_viewport[0], last_viewport[1], (GLsizei)last_viewport[2], (GLsizei)last_viewport[3]);
    glScissor(last_scissor_box[0], last_scissor_box[1], (GLsizei)last_scissor_box[2], (GLsizei)last_scissor_box[3]);
    glShadeModel(last_shade_model);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, last_tex_env_mode);
}

void ImGui_ImplOpenGL2_UpdateTexture(ImTextureData* tex)
{
    // Backup GL_UNPACK state that we modify, restore on exit.
    GLint last_unpack_row_length = 0; GL_CALL(glGetIntegerv(GL_UNPACK_ROW_LENGTH, &last_unpack_row_length));
    GLint last_unpack_alignment = 0; GL_CALL(glGetIntegerv(GL_UNPACK_ALIGNMENT, &last_unpack_alignment));

    if (tex->Status == ImTextureStatus_WantCreate)
    {
        // Create and upload new texture to graphics system
        //IMGUI_DEBUG_LOG("UpdateTexture #%03d: WantCreate %dx%d\n", tex->UniqueID, tex->Width, tex->Height);
        IM_ASSERT(tex->TexID == ImTextureID_Invalid && tex->BackendUserData == nullptr);
        IM_ASSERT(tex->Format == ImTextureFormat_RGBA32);
        const void* pixels = tex->GetPixels();
        GLuint gl_texture_id = 0;

        // Upload texture to graphics system (bilinear sampling is required).
        GLint last_texture;
        GL_CALL(glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_texture));
        GL_CALL(glGenTextures(1, &gl_texture_id));
        GL_CALL(glBindTexture(GL_TEXTURE_2D, gl_texture_id));
        GL_CALL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR));
        GL_CALL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR));
        GL_CALL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP));
        GL_CALL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP));
        GL_CALL(glPixelStorei(GL_UNPACK_ROW_LENGTH, 0));
        GL_CALL(glPixelStorei(GL_UNPACK_ALIGNMENT, 1));
        GL_CALL(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex->Width, tex->Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels));

        // Store identifiers
        tex->SetTexID((ImTextureID)(intptr_t)gl_texture_id);
        tex->SetStatus(ImTextureStatus_OK);

        // Restore state
        GL_CALL(glBindTexture(GL_TEXTURE_2D, last_texture));
    }
    else if (tex->Status == ImTextureStatus_WantUpdates)
    {
        // Update selected blocks. We only ever write to textures regions which have never been used before!
        // This backend choose to use tex->Updates[] but you can use tex->UpdateRect to upload a single region.
        GLint last_texture;
        GL_CALL(glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_texture));

        GLuint gl_tex_id = (GLuint)(intptr_t)tex->TexID;
        GL_CALL(glBindTexture(GL_TEXTURE_2D, gl_tex_id));
        GL_CALL(glPixelStorei(GL_UNPACK_ROW_LENGTH, tex->Width));
        GL_CALL(glPixelStorei(GL_UNPACK_ALIGNMENT, 1));
        for (ImTextureRect& r : tex->Updates)
            GL_CALL(glTexSubImage2D(GL_TEXTURE_2D, 0, r.x, r.y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, tex->GetPixelsAt(r.x, r.y)));
        GL_CALL(glPixelStorei(GL_UNPACK_ROW_LENGTH, 0));
        GL_CALL(glBindTexture(GL_TEXTURE_2D, last_texture)); // Restore state
        tex->SetStatus(ImTextureStatus_OK);
    }
    else if (tex->Status == ImTextureStatus_WantDestroy)
    {
        GLuint gl_tex_id = (GLuint)(intptr_t)tex->TexID;
        glDeleteTextures(1, &gl_tex_id);

        // Clear identifiers and mark as destroyed (in order to allow e.g. calling InvalidateDeviceObjects while running)
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }

    // Restore GL_UNPACK state
    GL_CALL(glPixelStorei(GL_UNPACK_ROW_LENGTH, last_unpack_row_length));
    GL_CALL(glPixelStorei(GL_UNPACK_ALIGNMENT, last_unpack_alignment));
}

bool    ImGui_ImplOpenGL2_CreateDeviceObjects()
{
    return true;
}

void    ImGui_ImplOpenGL2_DestroyDeviceObjects()
{
    ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData();
    if (bd != nullptr)
        ImGui_ImplOpenGL2_DestroyGl3Objects(bd);
    for (ImTextureData* tex : ImGui::GetPlatformIO().Textures)
        if (tex->RefCount == 1)
        {
            tex->SetStatus(ImTextureStatus_WantDestroy);
            ImGui_ImplOpenGL2_UpdateTexture(tex);
        }
}

bool    ImGui_ImplOpenGL2_Init()
{
    ImGuiIO& io = ImGui::GetIO();
    IMGUI_CHECKVERSION();
    IM_ASSERT(io.BackendRendererUserData == nullptr && "Already initialized a renderer backend!");

    // Setup backend capabilities flags
    ImGui_ImplOpenGL2_Data* bd = IM_NEW(ImGui_ImplOpenGL2_Data)();
    io.BackendRendererUserData = (void*)bd;
    io.BackendRendererName = "imgui_impl_opengl2";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;       // We can honor ImGuiPlatformIO::Textures[] requests during render.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;      // Supported in both GL3 (glDrawElementsBaseVertex) and GL2 fallback.

    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    platform_io.Renderer_RenderState = &bd->Bridge;
    platform_io.DrawCallback_ResetRenderState = ImGui_ImplOpenGL2_DrawCallback_ResetRenderState;
    platform_io.DrawCallback_SetSamplerLinear = ImGui_ImplOpenGL2_DrawCallback_SetSamplerLinear;
    platform_io.DrawCallback_SetSamplerNearest = ImGui_ImplOpenGL2_DrawCallback_SetSamplerNearest;
    platform_io.DrawCallback_SetSamplerFromTex = ImGui_ImplOpenGL2_DrawCallback_SetSamplerFromTex;

    return true;
}

void    ImGui_ImplOpenGL2_Shutdown()
{
    ImGui_ImplOpenGL2_Data* bd = ImGui_ImplOpenGL2_GetBackendData();
    IM_ASSERT(bd != nullptr && "No renderer backend to shutdown, or already shutdown?");
    ImGuiIO& io = ImGui::GetIO();
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();

    ImGui_ImplOpenGL2_DestroyDeviceObjects();

    if (bd->Gl3CpuVtx) { IM_FREE(bd->Gl3CpuVtx); bd->Gl3CpuVtx = nullptr; bd->Gl3CpuVtxCap = 0; }
    if (bd->Gl3CpuIdx) { IM_FREE(bd->Gl3CpuIdx); bd->Gl3CpuIdx = nullptr; bd->Gl3CpuIdxCap = 0; }

    io.BackendRendererName = nullptr;
    io.BackendRendererUserData = nullptr;
    io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset);
    platform_io.Renderer_RenderState = nullptr;
    platform_io.ClearRendererHandlers();
    IM_DELETE(bd);
}

//-----------------------------------------------------------------------------

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#endif // #ifndef IMGUI_DISABLE
