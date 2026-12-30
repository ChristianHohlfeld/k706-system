// Native OpenGL ES 3.0 implementation of Kern's GL entry points (kern/include/kern/gfx/gl.h).
// Replaces the browser's `kern_gl` import object (kern/web/kern.mjs:594-707) one to one:
//  - GL object names are already u32 handles with 0 = null, so they pass through.
//  - Uniform locations: Kern treats 0 as "not active" (gl.h), GLES uses -1, and 0 is a valid location.
//    The slot handed to Kern is therefore location + 1 (kern.mjs does the same with its own table).
//  - Extension names: WebGL names are mapped to the GLES ones (EXT_disjoint_timer_query_webgl2 -> GL_EXT_disjoint_timer_query).
//  - Timer queries use the extension's 64-bit result getter (eglGetProcAddress), as WebGL's QUERY_RESULT does.
// Test build only (K706 investigation, 30.12.2026); not part of Chris' repositories.
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "kern/gfx/gl.h"

using namespace kern;

namespace {
bool has_gl_extension(const char* gl_name) {
  const char* all = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
  if (!all) return false;
  const std::size_t n = std::strlen(gl_name);
  for (const char* p = all; (p = std::strstr(p, gl_name)) != nullptr; p += n)
    if ((p == all || p[-1] == ' ') && (p[n] == ' ' || p[n] == 0)) return true;
  return false;
}
using GetQueryObjectui64v = void (*)(GLuint, GLenum, GLuint64*);
GetQueryObjectui64v g_query_u64 = nullptr;
bool g_timer = false;
#ifndef GL_GPU_DISJOINT_EXT
#define GL_GPU_DISJOINT_EXT 0x8FBB
#endif
}  // namespace

namespace kern::gl {
extern "C" {
u32 createBuffer() { GLuint b = 0; glGenBuffers(1, &b); return b; }
void deleteBuffer(u32 b) { GLuint x = b; glDeleteBuffers(1, &x); }
void bindBuffer(u32 target, u32 b) { glBindBuffer(target, b); }
void bufferData(u32 target, const void* data, u32 bytes, u32 usage) { glBufferData(target, bytes, data, usage); }
void bufferSubData(u32 target, u32 offset, const void* data, u32 bytes) { glBufferSubData(target, offset, bytes, data); }
u32 createVertexArray() { GLuint v = 0; glGenVertexArrays(1, &v); return v; }
void deleteVertexArray(u32 v) { GLuint x = v; glDeleteVertexArrays(1, &x); }
void bindVertexArray(u32 v) { glBindVertexArray(v); }
void enableVertexAttribArray(u32 i) { glEnableVertexAttribArray(i); }
void vertexAttribPointer(u32 i, i32 size, u32 type, i32 normalized, i32 stride, i32 offset) {
  glVertexAttribPointer(i, size, type, normalized ? GL_TRUE : GL_FALSE, stride, reinterpret_cast<const void*>(static_cast<intptr_t>(offset)));
}
void vertexAttribDivisor(u32 i, u32 d) { glVertexAttribDivisor(i, d); }

u32 createTexture() { GLuint t = 0; glGenTextures(1, &t); return t; }
void deleteTexture(u32 t) { GLuint x = t; glDeleteTextures(1, &x); }
void bindTexture(u32 target, u32 t) { glBindTexture(target, t); }
void activeTexture(u32 unit) { glActiveTexture(unit); }
void texImage2D(u32 target, i32 level, i32 internal, i32 w, i32 h, u32 format, u32 type, const void* data, u32) {
  glTexImage2D(target, level, internal, w, h, 0, format, type, data);
}
void texParameteri(u32 target, u32 pname, i32 value) { glTexParameteri(target, pname, value); }
void generateMipmap(u32 target) { glGenerateMipmap(target); }

u32 createFramebuffer() { GLuint f = 0; glGenFramebuffers(1, &f); return f; }
void deleteFramebuffer(u32 f) { GLuint x = f; glDeleteFramebuffers(1, &x); }
void bindFramebuffer(u32 target, u32 f) { glBindFramebuffer(target, f); }
void framebufferTexture2D(u32 target, u32 attachment, u32 tex_target, u32 t, i32 level) {
  glFramebufferTexture2D(target, attachment, tex_target, t, level);
}
u32 checkFramebufferStatus(u32 target) { return glCheckFramebufferStatus(target); }
void drawBuffers(const u32* buffers, i32 count) {
  GLenum list[8];
  const i32 n = count < 8 ? count : 8;
  for (i32 i = 0; i < n; ++i) list[i] = buffers[i];
  glDrawBuffers(n, list);
}
void readBuffer(u32 src) { glReadBuffer(src); }
u32 createRenderbuffer() { GLuint r = 0; glGenRenderbuffers(1, &r); return r; }
void deleteRenderbuffer(u32 r) { GLuint x = r; glDeleteRenderbuffers(1, &x); }
void bindRenderbuffer(u32 target, u32 r) { glBindRenderbuffer(target, r); }
void renderbufferStorage(u32 target, u32 internal, i32 w, i32 h) { glRenderbufferStorage(target, internal, w, h); }
void framebufferRenderbuffer(u32 target, u32 attachment, u32 rb_target, u32 r) { glFramebufferRenderbuffer(target, attachment, rb_target, r); }

u32 createShader(u32 type) { return glCreateShader(type); }
void shaderSource(u32 s, const char* src, u32 length) { const GLint len = static_cast<GLint>(length); glShaderSource(s, 1, &src, &len); }
void compileShader(u32 s) { glCompileShader(s); }
i32 getShaderParameter(u32 s, u32 pname) { GLint v = 0; glGetShaderiv(s, pname, &v); return v; }
u32 getShaderInfoLog(u32 s, char* out, u32 capacity) {
  GLsizei n = 0;
  if (capacity) glGetShaderInfoLog(s, static_cast<GLsizei>(capacity), &n, out);
  return static_cast<u32>(n);
}
void deleteShader(u32 s) { glDeleteShader(s); }
u32 createProgram() { return glCreateProgram(); }
void attachShader(u32 p, u32 s) { glAttachShader(p, s); }
void linkProgram(u32 p) { glLinkProgram(p); }
i32 getProgramParameter(u32 p, u32 pname) { GLint v = 0; glGetProgramiv(p, pname, &v); return v; }
u32 getProgramInfoLog(u32 p, char* out, u32 capacity) {
  GLsizei n = 0;
  if (capacity) glGetProgramInfoLog(p, static_cast<GLsizei>(capacity), &n, out);
  return static_cast<u32>(n);
}
void deleteProgram(u32 p) { glDeleteProgram(p); }
void useProgram(u32 p) { glUseProgram(p); }
u32 getUniformLocation(u32 p, const char* name, u32 length) {
  const std::string n(name, length);
  const GLint l = glGetUniformLocation(p, n.c_str());
  return l < 0 ? 0u : static_cast<u32>(l) + 1u;
}
#define LOC(l) static_cast<GLint>((l) - 1)
void uniform1i(u32 l, i32 v) { if (l) glUniform1i(LOC(l), v); }
void uniform1f(u32 l, f32 v) { if (l) glUniform1f(LOC(l), v); }
void uniform2f(u32 l, f32 x, f32 y) { if (l) glUniform2f(LOC(l), x, y); }
void uniform3f(u32 l, f32 x, f32 y, f32 z) { if (l) glUniform3f(LOC(l), x, y, z); }
void uniform4f(u32 l, f32 x, f32 y, f32 z, f32 w) { if (l) glUniform4f(LOC(l), x, y, z, w); }
void uniform3fv(u32 l, const f32* v, i32 count) { if (l) glUniform3fv(LOC(l), count, v); }
void uniform4fv(u32 l, const f32* v, i32 count) { if (l) glUniform4fv(LOC(l), count, v); }
void uniformMatrix4fv(u32 l, const f32* v, i32 count) { if (l) glUniformMatrix4fv(LOC(l), count, GL_FALSE, v); }
#undef LOC

void enable(u32 cap) { glEnable(cap); }
void disable(u32 cap) { glDisable(cap); }
void depthFunc(u32 f) { glDepthFunc(f); }
void depthMask(i32 flag) { glDepthMask(flag ? GL_TRUE : GL_FALSE); }
void blendFunc(u32 s, u32 d) { glBlendFunc(s, d); }
void cullFace(u32 mode) { glCullFace(mode); }
void colorMask(i32 r, i32 g, i32 b, i32 a) { glColorMask(r ? GL_TRUE : GL_FALSE, g ? GL_TRUE : GL_FALSE, b ? GL_TRUE : GL_FALSE, a ? GL_TRUE : GL_FALSE); }
void clearColor(f32 r, f32 g, f32 b, f32 a) { glClearColor(r, g, b, a); }
void clearDepth(f32 d) { glClearDepthf(d); }
void clear(u32 mask) { glClear(mask); }
void viewport(i32 x, i32 y, i32 w, i32 h) { glViewport(x, y, w, h); }
void scissor(i32 x, i32 y, i32 w, i32 h) { glScissor(x, y, w, h); }
void polygonOffset(f32 f, f32 u) { glPolygonOffset(f, u); }
void drawArrays(u32 mode, i32 first, i32 count) { glDrawArrays(mode, first, count); }
void drawArraysInstanced(u32 mode, i32 first, i32 count, i32 n) { glDrawArraysInstanced(mode, first, count, n); }
void drawElementsInstanced(u32 mode, i32 count, u32 type, i32 offset, i32 n) {
  glDrawElementsInstanced(mode, count, type, reinterpret_cast<const void*>(static_cast<intptr_t>(offset)), n);
}

i32 getExtension(const char* name, u32 length) {
  const std::string n(name, length);
  if (n == "EXT_disjoint_timer_query_webgl2") {
    if (!has_gl_extension("GL_EXT_disjoint_timer_query")) return 0;
    g_query_u64 = reinterpret_cast<GetQueryObjectui64v>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
    g_timer = g_query_u64 != nullptr;
    return g_timer ? 1 : 0;
  }
  return has_gl_extension(("GL_" + n).c_str()) ? 1 : 0;   // EXT_color_buffer_float, EXT_color_buffer_half_float
}
u32 createQuery() { GLuint q = 0; glGenQueries(1, &q); return q; }
void deleteQuery(u32 q) { GLuint x = q; glDeleteQueries(1, &x); }
void beginQuery(u32 target, u32 q) { glBeginQuery(target, q); }
void endQuery(u32 target) { glEndQuery(target); }
i32 queryAvailable(u32 q) { GLuint v = 0; glGetQueryObjectuiv(q, GL_QUERY_RESULT_AVAILABLE, &v); return v ? 1 : 0; }
f64 queryResultMs(u32 q) {
  if (!g_query_u64) return 0;
  GLuint64 ns = 0;
  g_query_u64(q, GL_QUERY_RESULT, &ns);
  return static_cast<f64>(ns) / 1e6;
}
i32 gpuDisjoint() {
  if (!g_timer) return 0;
  GLint v = 0;
  glGetIntegerv(GL_GPU_DISJOINT_EXT, &v);
  return v ? 1 : 0;
}
}  // extern "C"
}  // namespace kern::gl
