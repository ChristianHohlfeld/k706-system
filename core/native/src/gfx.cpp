#include "gfx.h"
#include "k706.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace k706 {

bool Gfx::hasStencil = true;

static const char* VS = R"(#version 300 es
layout(location=0) in vec2 aPos; layout(location=1) in vec2 aUV; layout(location=2) in vec4 aCol;
uniform vec2 uView; uniform float uFlip;
out highp vec2 vPos; out highp vec2 vUV; out mediump vec4 vCol;
void main(){ vPos=aPos; vUV=aUV; vCol=aCol; vec2 n=aPos/uView*2.0-1.0; gl_Position=vec4(n.x,-n.y*uFlip,0.0,1.0); }
)";

static const char* FS = R"(#version 300 es
precision highp float;
in highp vec2 vPos; in highp vec2 vUV; in mediump vec4 vCol;
uniform int uMode; uniform sampler2D uTex;
uniform vec3 uM0; uniform vec3 uM1;
uniform vec4 uStops[8]; uniform float uPos[8]; uniform int uN; uniform float uAlpha;
uniform vec4 uRect; uniform vec2 uSig;
out vec4 o;
vec4 grad(float t){
  t=clamp(t,0.0,1.0);
  if(t<=uPos[0]) return uStops[0];
  for(int i=1;i<8;i++){
    if(i>=uN) break;
    if(t<=uPos[i]){ float f=(t-uPos[i-1])/max(uPos[i]-uPos[i-1],1e-6); return mix(uStops[i-1],uStops[i],f); }
  }
  return uStops[uN-1];
}
vec2 erf2(vec2 x){ vec2 s=sign(x), a=abs(x); x=1.0+(0.278393+(0.230389+0.078108*(a*a))*a)*a; x*=x; return s-s/(x*x); }
float gauss(float x,float s){ return exp(-(x*x)/(2.0*s*s))/(2.5066283*s); }
float rbx(float x,float y,float s,float c,vec2 h){
  float d=min(h.y-c-abs(y),0.0); float cv=h.x-c+sqrt(max(0.0,c*c-d*d));
  vec2 i=0.5+0.5*erf2((x+vec2(-cv,cv))*(0.70710678/s)); return i.y-i.x;
}
float rshadow(vec2 lo,vec2 hi,vec2 p,float s,float c){
  vec2 ce=(lo+hi)*0.5; vec2 h=(hi-lo)*0.5; p-=ce;
  float l=p.y-h.y, u=p.y+h.y; float st=clamp(-3.0*s,l,u), en=clamp(3.0*s,l,u);
  float stp=(en-st)/4.0; float y=st+stp*0.5; float v=0.0;
  for(int i=0;i<4;i++){ v+=rbx(p.x,p.y-y,s,c,h)*gauss(y,s)*stp; y+=stp; }
  return v;
}
void main(){
  vec4 c;
  if(uMode==0) c=vCol;
  else if(uMode==1){ c=texture(uTex,vUV)*vCol.a; }
  else if(uMode==7){ c=texture(uTex,vUV)*vCol; }
  else if(uMode==2){ c=vCol*texture(uTex,vUV).r; }
  else if(uMode==3||uMode==4){
    vec2 p=vec2(dot(uM0,vec3(vPos,1.0)),dot(uM1,vec3(vPos,1.0)));
    vec4 g=grad(uMode==3?p.x:length(p)); c=vec4(g.rgb*g.a,g.a)*uAlpha;
  } else if(uMode==5){
    vec2 p=vec2(dot(uM0,vec3(vPos,1.0)),dot(uM1,vec3(vPos,1.0))); c=texture(uTex,p)*uAlpha;
  } else {
    float a = uSig.x < 0.01 ? ((vPos.x>=uRect.x&&vPos.x<=uRect.z&&vPos.y>=uRect.y&&vPos.y<=uRect.w)?1.0:0.0)
                            : clamp(rshadow(uRect.xy,uRect.zw,vPos,uSig.x,uSig.y),0.0,1.0);
    c=vCol*a;
  }
  o=c;
}
)";

static GLuint compile(GLenum t, const char* src) {
    GLuint s = glCreateShader(t);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, nullptr, log); KLOGW("Shader: %s", log); glDeleteShader(s); return 0; }
    return s;
}

static const char* MARKE_VS = R"(#version 300 es
void main(){ gl_Position=vec4(gl_VertexID==1?3.0:-1.0, gl_VertexID==2?3.0:-1.0, 0.0, 1.0); }
)";
// Drei Punkte je Kachel (Blend ONE, ONE_MINUS_SRC_ALPHA). Ein Punkt allein kann auf einer bestimmten Farbe wirkungslos sein: heller auf
// Weiss, dunkler auf Schwarz. Zusammen aendert immer mindestens einer etwas: Der erste bliebe nur auf dunklem reinem Rot gleich, der zweite
// nur auf reinem Gruen, der dritte nur auf Weiss.
static const char* MARKE_FS = R"(#version 300 es
precision highp float;
precision highp int;
uniform int uNr;
out vec4 o;
void main(){
  ivec2 p=ivec2(gl_FragCoord.xy)&15;
  int c=p.x+p.y*16;
  o=c==uNr?vec4(3.0,0.0,0.0,4.0)/255.0:c==(uNr^136)?vec4(0.0,3.0,0.0,4.0)/255.0:c==(uNr^85)?vec4(1.0,1.0,1.0,0.0)/255.0:vec4(0.0);
}
)";

Texture::~Texture() { release(); }
void Texture::release() {
    if (fbo) glDeleteFramebuffers(1, &fbo);
    if (msFbo) glDeleteFramebuffers(1, &msFbo);
    if (msColor) glDeleteRenderbuffers(1, &msColor);
    if (msDepth) glDeleteRenderbuffers(1, &msDepth);
    if (id) glDeleteTextures(1, &id);
    id = fbo = msFbo = msColor = msDepth = 0;
}

bool Gfx::init() {
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {}   // Altlasten vorheriger Aufrufe verwerfen
    GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) return false;
    prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(prog, sizeof log, nullptr, log); KLOGW("Link: %s", log); return false; }
    uView = glGetUniformLocation(prog, "uView"); uFlip = glGetUniformLocation(prog, "uFlip");
    uMode = glGetUniformLocation(prog, "uMode"); uTex = glGetUniformLocation(prog, "uTex");
    uM0 = glGetUniformLocation(prog, "uM0"); uM1 = glGetUniformLocation(prog, "uM1");
    uStops = glGetUniformLocation(prog, "uStops"); uPos = glGetUniformLocation(prog, "uPos");
    uN = glGetUniformLocation(prog, "uN"); uAlpha = glGetUniformLocation(prog, "uAlpha");
    uRect = glGetUniformLocation(prog, "uRect"); uSig = glGetUniformLocation(prog, "uSig");
    vs = compile(GL_VERTEX_SHADER, MARKE_VS); fs = compile(GL_FRAGMENT_SHADER, MARKE_FS);
    if (!vs || !fs) return false;
    markeProg = glCreateProgram();
    glAttachShader(markeProg, vs); glAttachShader(markeProg, fs);
    glLinkProgram(markeProg);
    glDeleteShader(vs); glDeleteShader(fs);
    glGetProgramiv(markeProg, GL_LINK_STATUS, &ok);
    if (!ok) { KLOGW("Link: Kachelmarke"); return false; }
    markeNr = glGetUniformLocation(markeProg, "uNr");
    glGenVertexArrays(1, &markeVao);
    glGenVertexArrays(1, &vao); glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 20, (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void*)8);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 20, (void*)16);
    GLint ms = 4; glGetIntegerv(GL_MAX_SAMPLES, &ms); maxSamples = ms;
    atlasTex = std::make_shared<Texture>();
    glGenTextures(1, &atlasTex->id);
    glBindTexture(GL_TEXTURE_2D, atlasTex->id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, GlyphAtlas::SIZE, GlyphAtlas::SIZE, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    atlasTex->w = atlasTex->h = GlyphAtlas::SIZE;
    atlas.dirtyY0 = 0; atlas.dirtyY1 = GlyphAtlas::SIZE;
    uploadAtlas();
    // v2.6.1 (Astra-Blocker 1): ein GL-Fehler bei der Initialisierung ist ein echter Fehler (vorher immer true)
    GLenum e = glGetError();
    if (e != GL_NO_ERROR) { KLOGW("GL-Initialisierung: Fehler 0x%x", e); return false; }
    if (!vao || !vbo || !atlasTex->id) { KLOGW("GL-Initialisierung: Objekte fehlen"); return false; }
    return true;
}

void Gfx::destroy() {
    atlasTex.reset();
    if (vbo) glDeleteBuffers(1, &vbo);
    if (vao) glDeleteVertexArrays(1, &vao);
    if (prog) glDeleteProgram(prog);
    if (markeVao) glDeleteVertexArrays(1, &markeVao);
    if (markeProg) glDeleteProgram(markeProg);
    vbo = vao = prog = markeVao = markeProg = 0;
}

void Gfx::kachelmarke(int w, int h) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glColorMask(1, 1, 1, 1);
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(markeProg);
    glUniform1i(markeNr, (GLint)(++marke * 37 & 255));   // 37: aufeinanderfolgende Lagen liegen weit auseinander
    glBindVertexArray(markeVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void Gfx::uploadAtlas() {
    if (atlas.dirtyY1 <= atlas.dirtyY0) return;
    glBindTexture(GL_TEXTURE_2D, atlasTex->id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, atlas.dirtyY0, GlyphAtlas::SIZE, atlas.dirtyY1 - atlas.dirtyY0, GL_RED, GL_UNSIGNED_BYTE,
                    atlas.pix.data() + (size_t)atlas.dirtyY0 * GlyphAtlas::SIZE);
    atlas.dirtyY0 = GlyphAtlas::SIZE; atlas.dirtyY1 = 0;
}

TexRef Gfx::makeTarget(int w, int h, int samples) {
    auto t = std::make_shared<Texture>();
    touch(t.get());
    t->w = w; t->h = h; t->flipY = true;
    char err[96] = {0};
    glGenTextures(1, &t->id);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->id, 0);
    samples = std::min(samples, maxSamples);
    if (samples > 1) {
        // Aufloese-FBO (nur Farbtextur) zuerst pruefen: in ihn wird jedes MSAA-Bild aufgeloest
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE) snprintf(err, sizeof err, "Aufloese-FBO 0x%x (%dx%d)", st, w, h);
        t->samples = samples;
        glGenRenderbuffers(1, &t->msColor);
        glBindRenderbuffer(GL_RENDERBUFFER, t->msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
        glGenRenderbuffers(1, &t->msDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, t->msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
        glGenFramebuffers(1, &t->msFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, t->msFbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t->msColor);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t->msDepth);
        st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE && !err[0]) snprintf(err, sizeof err, "MSAA-FBO 0x%x (%dx%d, %dx)", st, w, h, samples);
    } else {
        glGenRenderbuffers(1, &t->msDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, t->msDepth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t->msDepth);
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE) snprintf(err, sizeof err, "FBO 0x%x (%dx%d)", st, w, h);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (err[0]) {
        KLOGW("FBO unvollstaendig: %s -> Ziel verworfen", err);
        if (fboError.empty()) fboError = err;
        return nullptr;                     // Texture-Destruktor gibt Textur, Renderbuffer und FBOs frei
    }
    return t;
}

TexRef Gfx::makeTwin(const Texture& ziel) {
    auto t = std::make_shared<Texture>();
    touch(t.get());
    t->w = ziel.w; t->h = ziel.h; t->flipY = true;
    glGenTextures(1, &t->id);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, t->w, t->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return t;
}

void Gfx::tausche(Texture* ziel, Texture* zwilling) {
    if (!ziel || !zwilling || !ziel->fbo || ziel->w != zwilling->w || ziel->h != zwilling->h) return;
    std::swap(ziel->id, zwilling->id);
    glBindFramebuffer(GL_FRAMEBUFFER, ziel->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ziel->id, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    touch(ziel); touch(zwilling);
}

TexRef Gfx::makeTexture(int w, int h, const uint32_t* argb, bool repeat, bool filter) {
    auto t = std::make_shared<Texture>();
    touch(t.get());
    t->w = w; t->h = h;
    std::vector<uint32_t> px((size_t)w * h);
    for (size_t i = 0; i < px.size(); i++) px[i] = premul(argb[i]);
    glGenTextures(1, &t->id);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    GLint f = filter ? GL_LINEAR : GL_NEAREST, wr = repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wr);
    return t;
}

uint32_t premul(uint32_t argb, float am) {
    float a = ((argb >> 24) & 255) / 255.f * am;
    if (a < 0) a = 0; if (a > 1) a = 1;
    uint32_t r = (uint32_t)(((argb >> 16) & 255) * a + 0.5f), g = (uint32_t)(((argb >> 8) & 255) * a + 0.5f),
             b = (uint32_t)((argb & 255) * a + 0.5f), A = (uint32_t)(a * 255 + 0.5f);
    return A << 24 | b << 16 | g << 8 | r;
}

Shader Shader::linear(float x0, float y0, float x1, float y1, std::initializer_list<uint32_t> cs) {
    Shader s; s.kind = LINEAR; s.x0 = x0; s.y0 = y0; s.x1 = x1; s.y1 = y1;
    s.n = 0;
    for (uint32_t c : cs) if (s.n < 8) s.colors[s.n++] = c;
    for (int i = 0; i < s.n; i++) s.pos[i] = s.n > 1 ? (float)i / (s.n - 1) : 0;
    return s;
}
Shader Shader::radial(float cx, float cy, float r, uint32_t c0, uint32_t c1) {
    Shader s; s.kind = RADIAL; s.x0 = cx; s.y0 = cy; s.r = r; s.n = 2; s.colors[0] = c0; s.colors[1] = c1; s.pos[0] = 0; s.pos[1] = 1;
    return s;
}

// ================================================================== Canvas
CanvasScratch* Gfx::takeScratch() {
    if (!scratchPool.empty()) {
        CanvasScratch* s = scratchPool.back().release();
        scratchPool.pop_back();
        return s;
    }
    scratchAllocs.fetch_add(1);
    CanvasScratch* s = new CanvasScratch();
    s->verts.reserve(4096);
    return s;
}

void Gfx::giveScratch(CanvasScratch* s) {
    s->verts.clear(); s->cs.clear(); s->cl.clear(); s->tris.clear();
    s->cps.clear(); s->fts.clear(); s->gids.clear(); s->advs.clear();
    scratchPool.emplace_back(s);
}

// ------------------------------------------------------------------ v2.15 Bildaufzeichnung (Strom)
// Jede Leinwand zeichnet zuerst auf (GL-Befehle, Uniform-Werte, alle Ecken des Bildes in EINEM Puffer) und fuehrt erst in
// end() aus: ein glBufferData je Bild statt je Stapel. Fuer das Fenster wird das Bild gehasht; ist es bitgenau gleich dem
// zuletzt praesentierten, entfallen Ausfuehrung und Swap (Renderer) – das Display zeigt ohnehin genau dieses Bild.
enum : uint32_t {
    O_SCISSOR_EN = 1, O_SCISSOR, O_BLEND, O_COLORMASK, O_STMASK, O_STFUNC, O_STOP, O_STOPSEP, O_CLR_STENCIL, O_CLR_COLOR,
    O_U1I, O_UF, O_UFV, O_TEX, O_DRAW
};

void Canvas::opF(uint32_t o, GLint loc, const float* v, int n, int vec) {
    int off = (int)fl.size();
    fl.insert(fl.end(), v, v + n);
    op(o, loc, n, off, vec);
}

void Gfx::clearAtlas() {
    for (Canvas* c : openCanvases) c->commit();
    atlas.clear();
    if (atlasTex) atlasTex->gen = atlas.generation;
}

static inline uint64_t mixWords(uint64_t h, const void* p, size_t bytes) {
    const uint8_t* b = (const uint8_t*)p;
    size_t n = bytes / 8;
    for (size_t i = 0; i < n; i++) {
        uint64_t w; memcpy(&w, b + i * 8, 8);
        h ^= w; h *= 0x9E3779B97F4A7C15ull; h ^= h >> 29;
    }
    for (size_t i = n * 8; i < bytes; i++) { h ^= b[i]; h *= 0x100000001B3ull; }
    return h ^ (uint64_t)bytes;
}

uint64_t Canvas::hashFrame() const {
    uint64_t h = 0xCBF29CE484222325ull ^ ((uint64_t)W << 32 | (uint32_t)H);
    h = mixWords(h, ops.data(), ops.size() * sizeof(GlOp));
    h = mixWords(h, fl.data(), fl.size() * sizeof(float));
    h = mixWords(h, arena.data(), arena.size() * sizeof(GfxVertex));
    return h;
}

void Canvas::reset() {
    ops.clear(); fl.clear(); arena.clear(); verts.clear();
    // naechster Abschnitt setzt den Zustand neu (zwischendurch kann eine andere Leinwand GL veraendert haben)
    curMode = -1; curStencil = -1; curTex = ~0u; curXf = (Xfer)-1; scissorDirty = true;
}

void Canvas::replay() {
    g.uploadAtlas();                                  // Atlas waechst innerhalb einer Generation nur (Plaetze bleiben)
    GLuint fb = 0;
    if (target) fb = target->samples > 1 ? target->msFbo : target->fbo;
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glViewport(0, 0, W, H);
    glUseProgram(g.prog);
    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glUniform2f(g.uView, (float)W, (float)H);
    glUniform1f(g.uFlip, 1.f);
    glUniform1i(g.uTex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_STENCIL_TEST);
    glColorMask(1, 1, 1, 1);
    if (segs == 0) {
        glStencilMask(0xFF); glClearStencil(0);
        glDisable(GL_SCISSOR_TEST);
        glClear(GL_STENCIL_BUFFER_BIT);
    }
    glEnable(GL_SCISSOR_TEST);
    segs++;
    if (!arena.empty()) glBufferData(GL_ARRAY_BUFFER, arena.size() * sizeof(GfxVertex), arena.data(), GL_STREAM_DRAW);
    for (const GlOp& o : ops) {
        switch (o.op) {
            case O_SCISSOR_EN: if (o.a) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST); break;
            case O_SCISSOR: glScissor(o.a, o.b, o.c, o.d); break;
            case O_BLEND: glBlendFunc((GLenum)o.a, (GLenum)o.b); break;
            case O_COLORMASK: glColorMask(o.a, o.a, o.a, o.a); break;
            case O_STMASK: glStencilMask((GLuint)o.a); break;
            case O_STFUNC: glStencilFunc((GLenum)o.a, o.b, (GLuint)o.c); break;
            case O_STOP: glStencilOp((GLenum)o.a, (GLenum)o.b, (GLenum)o.c); break;
            case O_STOPSEP: glStencilOpSeparate((GLenum)o.a, (GLenum)o.b, (GLenum)o.c, (GLenum)o.d); break;
            case O_CLR_STENCIL: glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT); break;
            case O_CLR_COLOR: { const float* f = &fl[o.c]; glClearColor(f[0], f[1], f[2], f[3]); glClear(GL_COLOR_BUFFER_BIT); break; }
            case O_U1I: glUniform1i(o.a, o.b); break;
            case O_UF: {
                const float* f = &fl[o.c];
                if (o.b == 1) glUniform1f(o.a, f[0]); else if (o.b == 2) glUniform2f(o.a, f[0], f[1]);
                else if (o.b == 3) glUniform3f(o.a, f[0], f[1], f[2]); else glUniform4f(o.a, f[0], f[1], f[2], f[3]);
                break;
            }
            case O_UFV: if (o.d == 4) glUniform4fv(o.a, o.b / 4, &fl[o.c]); else glUniform1fv(o.a, o.b, &fl[o.c]); break;
            case O_TEX: glBindTexture(GL_TEXTURE_2D, (GLuint)o.a); break;
            case O_DRAW: glDrawArrays(GL_TRIANGLES, o.a, o.b); break;
        }
    }
    reset();
}

void Canvas::commit() {
    flush();
    if (ops.empty()) return;
    noSkip = true;
    replay();
}

Canvas::Canvas(Gfx& gg, int w, int h, Texture* t) : g(gg), W(w), H(h), target(t), sc(gg.takeScratch()),
    verts(sc->verts), cs(sc->cs), cl(sc->cl), tris(sc->tris), cps(sc->cps), fts(sc->fts), gids(sc->gids), advs(sc->advs),
    ops(sc->ops), fl(sc->fl), arena(sc->arena) {
    State s; s.cl = 0; s.ct = 0; s.cr = (float)w; s.cb = (float)h; s.clipId = 0;
    st.push_back(s);
}
Canvas::~Canvas() {
    flush();
    if (open || !ops.empty()) {                       // ohne end(): Aufgezeichnetes trotzdem ausfuehren
        replay(); open = false;
        auto& oc = g.openCanvases; oc.erase(std::remove(oc.begin(), oc.end(), this), oc.end());
    }
    g.giveScratch(sc);
}

void Canvas::begin() {
    // v2.15: nur Aufzeichnung beginnen; den Grundzustand setzt replay() je Abschnitt
    if (!open) { open = true; g.openCanvases.push_back(this); }
    ops.clear(); fl.clear(); arena.clear(); verts.clear();
    segs = 0; noSkip = false; skipped = false;
    scissorDirty = true; curMode = -1; curStencil = -1; appliedClip = 0; curTex = 0; curXf = XF_SRC_OVER;
}

void Canvas::end() {
    flush();
    if (!open && ops.empty()) return;
    if (skippable && !noSkip && segs == 0) {
        frameHash = hashFrame();
        if (g.shownValid && frameHash == g.shownHash) {
            skipped = true; g.framesSkipped++;
            ops.clear(); fl.clear(); arena.clear();
            open = false;
            auto& oc = g.openCanvases; oc.erase(std::remove(oc.begin(), oc.end(), this), oc.end());
            return;
        }
    } else frameHash = 0;
    replay();
    open = false;
    { auto& oc = g.openCanvases; oc.erase(std::remove(oc.begin(), oc.end(), this), oc.end()); }
    if (skippable) g.framesDrawn++;
    if (target) g.touch(target);
    if (target && target->samples > 1) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, target->msFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target->fbo);
        glDisable(GL_SCISSOR_TEST);
        if (rsY0 >= 0 && rsY1 > rsY0) {                 // nur ein Streifen (Zeilen von oben; das Ziel zaehlt von unten)
            const int y0 = std::max(0, H - rsY1), y1 = std::min(H, H - rsY0);
            glBlitFramebuffer(0, y0, W, y1, 0, y0, W, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        } else glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        GLenum inv[] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_STENCIL_ATTACHMENT};
        glBindFramebuffer(GL_FRAMEBUFFER, target->msFbo);
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, inv);
    }
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

float Canvas::tol() const { return 0.2f; }

int Canvas::save() { st.push_back(st.back()); return (int)st.size() - 1; }
void Canvas::restore() {
    if (st.size() <= 1) return;
    State old = st.back(); st.pop_back();
    if (old.cl != st.back().cl || old.ct != st.back().ct || old.cr != st.back().cr || old.cb != st.back().cb) scissorDirty = true;
}
void Canvas::restoreToCount(int n) { while ((int)st.size() > std::max(1, n)) restore(); }
void Canvas::translate(float x, float y) { st.back().m = st.back().m * Mat::translate(x, y); }
void Canvas::scale(float sx, float sy) { st.back().m = st.back().m * Mat::scale(sx, sy); }
void Canvas::scale(float sx, float sy, float px, float py) { translate(px, py); scale(sx, sy); translate(-px, -py); }
void Canvas::rotate(float deg) { st.back().m = st.back().m * Mat::rotateDeg(deg); }
void Canvas::concat(const Mat& m) { st.back().m = st.back().m * m; }

void Canvas::clipRect(float l, float t, float r, float b) {
    const Mat& m = st.back().m;
    float xs[4], ys[4];
    m.map(l, t, xs[0], ys[0]); m.map(r, t, xs[1], ys[1]); m.map(r, b, xs[2], ys[2]); m.map(l, b, xs[3], ys[3]);
    float L = *std::min_element(xs, xs + 4), R = *std::max_element(xs, xs + 4), T = *std::min_element(ys, ys + 4), B = *std::max_element(ys, ys + 4);
    State& s = st.back();
    s.cl = std::max(s.cl, L); s.ct = std::max(s.ct, T); s.cr = std::min(s.cr, R); s.cb = std::min(s.cb, B);
    scissorDirty = true;
}

void Canvas::clipPath(const Path& p) {
    State& s = st.back();
    float l, t, r, b;
    if (p.bounds(l, t, r, b)) clipRect(l, t, r, b);
    auto np = std::make_shared<Path>(p);
    if (s.clipPath) {   // Verschachtelt: beide Pfade in Geraetekoordinaten vereinen (Schnitt ueber Stencil-Kette)
        Path chain; chain = *s.clipPath; chain.transform(s.clipM);
        Path cur = p; cur.transform(s.m);
        // Kennzeichen: zweiter Pfad nach Marker (Schnitt). Vereinfachung: nur der juengere Pfad + Rechteck-Schnitt
        (void)chain;
        s.clipPath = std::make_shared<Path>(cur); s.clipM = Mat();
    } else { s.clipPath = np; s.clipM = s.m; }
    s.clipId = ++clipCounter;
}

void Canvas::applyScissor() {
    if (!scissorDirty) return;
    const State& s = st.back();
    int l = (int)std::floor(s.cl + 0.5f), t = (int)std::floor(s.ct + 0.5f), r = (int)std::floor(s.cr + 0.5f), b = (int)std::floor(s.cb + 0.5f);
    l = clampv(l, 0, W); r = clampv(r, 0, W); t = clampv(t, 0, H); b = clampv(b, 0, H);
    if (r < l) r = l; if (b < t) b = t;
    op(O_SCISSOR, l, H - b, r - l, b - t);
    scissorDirty = false;
}

void Canvas::setBatch(int mode, const Texture* t, int stencil, Xfer xf) {
    GLuint tex = t ? t->id : 0;
    bool needClip = st.back().clipId != appliedClip;
    if (needClip || scissorDirty || mode != curMode || tex != curTex || stencil != curStencil || xf != curXf || mode >= M_LINEAR) flush();
    if (needClip) applyClipPath();
    applyScissor();
    if (mode != curMode) { op(O_U1I, g.uMode, mode); curMode = mode; }
    if (tex != curTex) { op(O_TEX, (int32_t)tex, 0, 0, t ? (int32_t)t->gen : 0); curTex = tex; }
    if (xf != curXf) {
        if (xf == XF_CLEAR) op(O_BLEND, GL_ZERO, GL_ZERO); else op(O_BLEND, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        curXf = xf;
    }
    if (stencil != curStencil) {
        bool clip = st.back().clipPath != nullptr;
        switch (stencil) {
            case 0:   // normal
                op(O_COLORMASK, 1); op(O_STMASK, 0);
                if (clip) op(O_STFUNC, GL_EQUAL, 0x80, 0x80); else op(O_STFUNC, GL_ALWAYS, 0, 0);
                op(O_STOP, GL_KEEP, GL_KEEP, GL_KEEP);
                break;
            case 1:   // Windungszahl (Nicht-Null)
                op(O_COLORMASK, 0); op(O_STMASK, 0x7F);
                if (clip) op(O_STFUNC, GL_EQUAL, 0x80, 0x80); else op(O_STFUNC, GL_ALWAYS, 0, 0);
                op(O_STOPSEP, GL_FRONT, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
                op(O_STOPSEP, GL_BACK, GL_KEEP, GL_KEEP, GL_DECR_WRAP);
                break;
            case 2:   // Abdeckung (Strich-Dreiecke)
                op(O_COLORMASK, 0); op(O_STMASK, 0x7F);
                if (clip) op(O_STFUNC, GL_EQUAL, 0x80, 0x80); else op(O_STFUNC, GL_ALWAYS, 0, 0);
                op(O_STOP, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
                break;
            case 3:   // Deckflaeche: wo Zaehler != 0, danach Zaehler loeschen
                op(O_COLORMASK, 1); op(O_STMASK, 0x7F);
                op(O_STFUNC, GL_NOTEQUAL, 0, 0x7F);
                op(O_STOP, GL_KEEP, GL_KEEP, GL_ZERO);
                break;
        }
        curStencil = stencil;
    }
}

void Canvas::applyClipPath() {
    const State& s = st.back();
    // Hoechstes Bit = innerhalb des Clip-Pfads. Erst ueberall loeschen, dann (falls vorhanden) neu setzen.
    op(O_SCISSOR_EN, 0);
    op(O_STMASK, 0x80); op(O_CLR_STENCIL);
    op(O_SCISSOR_EN, 1); scissorDirty = true;
    appliedClip = s.clipId;
    curStencil = -1;
    if (!s.clipPath) return;
    s.clipPath->flatten(s.clipM, tol(), cs, cl);
    std::vector<Pt> fan; fanTriangles(cs, fan);
    if (fan.empty()) return;
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (auto& p : fan) { l = std::min(l, p.x); r = std::max(r, p.x); t = std::min(t, p.y); b = std::max(b, p.y); }
    op(O_SCISSOR_EN, 0);
    op(O_COLORMASK, 0); op(O_STMASK, 0x7F); op(O_STFUNC, GL_ALWAYS, 0, 0);
    op(O_STOPSEP, GL_FRONT, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
    op(O_STOPSEP, GL_BACK, GL_KEEP, GL_KEEP, GL_DECR_WRAP);
    op(O_U1I, g.uMode, M_SOLID); curMode = M_SOLID;
    int first = (int)arena.size();
    for (auto& p : fan) arena.push_back({p.x, p.y, 0, 0, 0});
    op(O_DRAW, first, (int)fan.size()); drawCalls++; triangles += fan.size()/3;
    op(O_STMASK, 0xFF); op(O_STFUNC, GL_NOTEQUAL, 0x80, 0x7F); op(O_STOP, GL_KEEP, GL_KEEP, GL_REPLACE);
    V q[6] = {{l, t, 0, 0, 0}, {r, t, 0, 0, 0}, {r, b, 0, 0, 0}, {l, t, 0, 0, 0}, {r, b, 0, 0, 0}, {l, b, 0, 0, 0}};
    first = (int)arena.size();
    arena.insert(arena.end(), q, q + 6);
    op(O_DRAW, first, 6); drawCalls++; triangles += 2;
    op(O_COLORMASK, 1);
    op(O_SCISSOR_EN, 1);
}

void Canvas::flush() {
    if (verts.empty()) return;
    int first = (int)arena.size();
    arena.insert(arena.end(), verts.begin(), verts.end());
    op(O_DRAW, first, (int)verts.size());
    triangles += verts.size()/3;
    drawCalls++;
    verts.clear();
}

static bool opaquePaint(const Paint& p) {
    if (p.xfer != XF_SRC_OVER) return false;
    if ((p.color >> 24) != 255) return false;
    if (p.shader) {
        if (p.shader->kind == Shader::PATTERN) return false;
        for (int i = 0; i < p.shader->n; i++) if ((p.shader->colors[i] >> 24) != 255) return false;
    }
    return true;
}

void Canvas::setPaintUniforms(const Paint& p, int& mode, const Texture*& tex) {
    tex = nullptr;
    if (!p.shader) { mode = M_SOLID; return; }
    const Shader& s = *p.shader;
    Mat inv = (st.back().m * s.local).inverse();
    float alpha = ((p.color >> 24) & 255) / 255.f;
    if (s.kind == Shader::PATTERN) {
        mode = M_PATTERN; tex = s.tex ? s.tex.get() : nullptr;
        float tw = s.tex ? (float)s.tex->w : 1, th = s.tex ? (float)s.tex->h : 1;
        { float m0[3] = {inv.a / tw, inv.c / tw, inv.e / tw}, m1[3] = {inv.b / th, inv.d / th, inv.f / th};
          opF(O_UF, g.uM0, m0, 3); opF(O_UF, g.uM1, m1, 3); opF(O_UF, g.uAlpha, &alpha, 1); }
        return;
    }
    float cols[32], pos[8];
    for (int i = 0; i < 8; i++) {
        uint32_t c = s.colors[std::min(i, std::max(0, s.n - 1))];
        cols[i * 4] = ((c >> 16) & 255) / 255.f; cols[i * 4 + 1] = ((c >> 8) & 255) / 255.f; cols[i * 4 + 2] = (c & 255) / 255.f; cols[i * 4 + 3] = ((c >> 24) & 255) / 255.f;
        pos[i] = s.pos[std::min(i, std::max(0, s.n - 1))];
    }
    opF(O_UFV, g.uStops, cols, 32, 4);
    opF(O_UFV, g.uPos, pos, 8, 1);
    op(O_U1I, g.uN, std::max(1, s.n));
    opF(O_UF, g.uAlpha, &alpha, 1);
    if (s.kind == Shader::LINEAR) {
        mode = M_LINEAR;
        float dx = s.x1 - s.x0, dy = s.y1 - s.y0, l2 = dx * dx + dy * dy;
        if (l2 < 1e-12f) l2 = 1e-12f;
        float Dx = dx / l2, Dy = dy / l2;
        float m0[3] = {Dx * inv.a + Dy * inv.b, Dx * inv.c + Dy * inv.d, Dx * (inv.e - s.x0) + Dy * (inv.f - s.y0)}, m1[3] = {0, 0, 0};
        opF(O_UF, g.uM0, m0, 3); opF(O_UF, g.uM1, m1, 3);
    } else {
        mode = M_RADIAL;
        float r = s.r > 0 ? s.r : 1;
        float m0[3] = {inv.a / r, inv.c / r, (inv.e - s.x0) / r}, m1[3] = {inv.b / r, inv.d / r, (inv.f - s.y0) / r};
        opF(O_UF, g.uM0, m0, 3); opF(O_UF, g.uM1, m1, 3);
    }
}

void Canvas::emitTris(const std::vector<Pt>& t, uint32_t pm) {
    for (auto& p : t) verts.push_back({p.x, p.y, 0, 0, pm});
}

void Canvas::paintTris(const std::vector<Pt>& t, const Paint& p, bool overlapping, bool nonzeroFan, float bl, float bt, float br, float bb) {
    if (t.empty()) return;
    int mode; const Texture* tex;
    uint32_t pm = premul(p.shader ? 0xFFFFFFFF : p.color, p.shader ? ((p.color >> 24) & 255) / 255.f : 1.f);
    if (p.xfer == XF_CLEAR) pm = 0xFFFFFFFF;
    bool direct = !nonzeroFan && (!overlapping || opaquePaint(p));
    if (direct) {
        if (p.shader) { flush(); setPaintUniforms(p, mode, tex); setBatch(mode, tex, 0, p.xfer); }
        else setBatch(M_SOLID, nullptr, 0, p.xfer);
        // setBatch kann fuer Verlauf flushen, danach Uniforms erneut setzen (Uniforms bleiben am Programm)
        if (p.shader) setPaintUniforms(p, mode, tex);
        emitTris(t, pm);
        if (p.shader) flush();
        return;
    }
    setBatch(M_SOLID, nullptr, nonzeroFan ? 1 : 2, XF_SRC_OVER);
    emitTris(t, 0);
    flush();
    if (p.shader) { setPaintUniforms(p, mode, tex); }
    else mode = M_SOLID, tex = nullptr;
    setBatch(mode, tex, 3, p.xfer);
    if (p.shader) setPaintUniforms(p, mode, tex);
    bl = std::floor(bl) - 1; bt = std::floor(bt) - 1; br = std::ceil(br) + 1; bb = std::ceil(bb) + 1;
    pushQuad(bl, bt, br, bb, 0, 0, 0, 0, pm);
    flush();
}

void Canvas::pushQuad(float l, float t, float r, float b, float u0, float v0, float u1, float v1, uint32_t c) {
    verts.push_back({l, t, u0, v0, c}); verts.push_back({r, t, u1, v0, c}); verts.push_back({r, b, u1, v1, c});
    verts.push_back({l, t, u0, v0, c}); verts.push_back({r, b, u1, v1, c}); verts.push_back({l, b, u0, v1, c});
}

void Canvas::clear(uint32_t argb) {
    flush();
    op(O_SCISSOR_EN, 0);
    float a = ((argb >> 24) & 255) / 255.f;
    float cc[4] = {((argb >> 16) & 255) / 255.f * a, ((argb >> 8) & 255) / 255.f * a, (argb & 255) / 255.f * a, a};
    int off = (int)fl.size(); fl.insert(fl.end(), cc, cc + 4); op(O_CLR_COLOR, 0, 0, off);
    op(O_SCISSOR_EN, 1);
    scissorDirty = true;
}

void Canvas::fillClip(uint32_t argb) {
    flush();
    applyScissor();
    op(O_COLORMASK, 1); curStencil = -1;              // der naechste Stapel setzt Maske und Stencil neu
    const float cc[4] = {((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, 1.f};
    int off = (int)fl.size(); fl.insert(fl.end(), cc, cc + 4); op(O_CLR_COLOR, 0, 0, off);
}

void Canvas::drawColor(uint32_t argb) {
    const State& s = st.back();
    Mat inv = s.m.inverse();
    (void)inv;
    std::vector<Pt> t = {{s.cl, s.ct}, {s.cr, s.ct}, {s.cr, s.cb}, {s.cl, s.ct}, {s.cr, s.cb}, {s.cl, s.cb}};
    Paint p(argb);
    setBatch(M_SOLID, nullptr, 0, XF_SRC_OVER);
    emitTris(t, premul(argb));
}

void Canvas::drawPath(const Path& path, const Paint& p, bool convex) {
    const Mat& m = st.back().m;
    path.flatten(m, tol(), cs, cl);
    if (cs.empty()) return;
    tris.clear();
    float bl = 1e9f, bt = 1e9f, br = -1e9f, bb = -1e9f;
    if (p.stroke) {
        float sc = std::sqrt(std::fabs(m.a * m.d - m.b * m.c));
        float w = p.width > 0 ? p.width * sc : 1.f;
        strokeTriangles(cs, cl, w, p.cap, p.join, p.miter, tris);
        for (auto& q : tris) { bl = std::min(bl, q.x); br = std::max(br, q.x); bt = std::min(bt, q.y); bb = std::max(bb, q.y); }
        // v2.15 (Strom): eine einzelne offene Strecke mit flachem/eckigem Ende besteht aus zwei Dreiecken ohne Ueberlappung –
        // direkt gezeichnet ist sie pixelgleich zur Stencil-Abdeckung, spart aber zwei Draw-Calls und landet im Stapel
        bool single = cs.size() == 1 && !cl[0] && cs[0].size() == 2 && p.cap != CAP_ROUND;
        paintTris(tris, p, !single, false, bl, bt, br, bb);
        return;
    }
    bool cvx = convex;
    if (!cvx && cs.size() == 1 && cs[0].size() >= 3) {
        const auto& c = cs[0]; size_t n = c.size(); int sign = 0; cvx = true;
        for (size_t i = 0; i < n && cvx; i++) {
            Pt a = c[i], b = c[(i + 1) % n], d = c[(i + 2) % n];
            float cr = (b.x - a.x) * (d.y - b.y) - (b.y - a.y) * (d.x - b.x);
            if (std::fabs(cr) < 1e-6f) continue;
            int sg = cr > 0 ? 1 : -1;
            if (sign == 0) sign = sg; else if (sg != sign) cvx = false;
        }
    }
    fanTriangles(cs, tris);
    for (auto& c : cs) for (auto& q : c) { bl = std::min(bl, q.x); br = std::max(br, q.x); bt = std::min(bt, q.y); bb = std::max(bb, q.y); }
    paintTris(tris, p, false, !(cvx && cs.size() == 1), bl, bt, br, bb);
}

void Canvas::drawAtlas(const Texture* tex, const GfxVertex* v, int n) {
    if (!tex || !tex->id || !v || n <= 0) return;
    setBatch(M_ATLAS, tex, 0, XF_SRC_OVER);
    const Mat& m = st.back().m;
    for (int i=0;i<n;++i) {
        Pt p; m.map(v[i].x, v[i].y, p.x, p.y);
        verts.push_back({p.x,p.y,v[i].u,v[i].v,premul(v[i].c)});
    }
}

void Canvas::drawTriangles(const float* xy, const uint32_t* argb, int n) {
    n -= n % 3;
    if (n <= 0) return;
    const Mat& m = st.back().m;
    setBatch(M_SOLID, nullptr, 0, XF_SRC_OVER);
    for (int i = 0; i < n; i++) {
        float x, y; m.map(xy[2 * i], xy[2 * i + 1], x, y);
        verts.push_back({x, y, 0, 0, premul(argb[i])});
    }
}

void Canvas::drawRaw(const GfxVertex* v, int n) {
    n -= n % 3;
    if (!v || n <= 0) return;
    setBatch(M_SOLID, nullptr, 0, XF_SRC_OVER);
    verts.insert(verts.end(), v, v + n);
}

void Canvas::mapPoint(float x, float y, float& ox, float& oy) const { st.back().m.map(x, y, ox, oy); }

void Canvas::drawFan(const float* xy, int m, uint32_t argb) {
    if (m < 3 || m > 16) return;
    const Mat& mt = st.back().m;
    setBatch(M_SOLID, nullptr, 0, XF_SRC_OVER);
    const uint32_t pm = premul(argb);
    float X[16], Y[16];
    for (int i = 0; i < m; i++) mt.map(xy[2 * i], xy[2 * i + 1], X[i], Y[i]);
    size_t b = verts.size();
    verts.resize(b + 3 * (size_t)(m - 2));
    V* v = &verts[b];
    for (int i = 1; i + 1 < m; i++) {
        *v++ = {X[0], Y[0], 0, 0, pm}; *v++ = {X[i], Y[i], 0, 0, pm}; *v++ = {X[i + 1], Y[i + 1], 0, 0, pm};
    }
}

void Canvas::fillCircle(float cx, float cy, float r, uint32_t argb) {
    if (r <= 0) return;
    Pt q[801];
    int n = circlePolygon(st.back().m, cx, cy, r, tol(), q);
    if (n < 3) return;                                             // wie fanTriangles: keine Dreiecke -> kein Stapelwechsel
    setBatch(M_SOLID, nullptr, 0, XF_SRC_OVER);
    const uint32_t pm = premul(argb);
    size_t b = verts.size();
    verts.resize(b + 3 * (size_t)(n - 2));
    V* v = &verts[b];
    for (int i = 1; i + 1 < n; i++) { *v++ = {q[0].x, q[0].y, 0, 0, pm}; *v++ = {q[i].x, q[i].y, 0, 0, pm}; *v++ = {q[i + 1].x, q[i + 1].y, 0, 0, pm}; }
}

void Canvas::drawRect(float l, float t, float r, float b, const Paint& p) {
    if (!p.stroke && st.back().m.isTranslateScale() && !p.shader && p.xfer == XF_SRC_OVER) {
        const Mat& m = st.back().m;
        float x0, y0, x1, y1; m.map(l, t, x0, y0); m.map(r, b, x1, y1);
        if (x1 < x0) std::swap(x0, x1); if (y1 < y0) std::swap(y0, y1);
        setBatch(M_SOLID, nullptr, 0, XF_SRC_OVER);
        pushQuad(x0, y0, x1, y1, 0, 0, 0, 0, premul(p.color));
        return;
    }
    Path path; path.addRect(l, t, r, b); drawPath(path, p, !p.stroke);
}
void Canvas::drawRoundRect(float l, float t, float r, float b, float rx, float ry, const Paint& p) {
    Path path; path.addRoundRect(l, t, r, b, rx, ry); drawPath(path, p, !p.stroke);
}
void Canvas::drawCircle(float cx, float cy, float r, const Paint& p) {
    if (r <= 0) return;
    Path path; path.addCircle(cx, cy, r); drawPath(path, p, !p.stroke);
}
void Canvas::drawOval(float l, float t, float r, float b, const Paint& p) { Path path; path.addOval(l, t, r, b); drawPath(path, p, !p.stroke); }
void Canvas::drawLine(float x0, float y0, float x1, float y1, const Paint& p) {
    Paint q = p; q.stroke = true;
    Path path; path.moveTo(x0, y0); path.lineTo(x1, y1); drawPath(path, q);
}
void Canvas::drawArc(float l, float t, float r, float b, float start, float sweep, bool useCenter, const Paint& p) {
    Path path;
    if (useCenter) { path.moveTo((l + r) / 2, (t + b) / 2); path.arcTo(l, t, r, b, start, sweep, false); path.close(); }
    else path.arcTo(l, t, r, b, start, sweep, true);
    drawPath(path, p);
}

void Canvas::drawTexture(const Texture* t, float l, float tp, float r, float b, float alpha, bool filter) {
    if (!t) return;
    drawTextureRegion(t, 0, 0, (float)t->w, (float)t->h, l, tp, r, b, alpha);
    (void)filter;
}

void Canvas::drawTextureRegion(const Texture* t, float sl, float st_, float sr, float sb, float l, float tp, float r, float b, float alpha) {
    if (!t || !t->id) return;
    const Mat& m = st.back().m;
    float x0, y0, x1, y1; m.map(l, tp, x0, y0); m.map(r, b, x1, y1);
    float u0 = sl / t->w, u1 = sr / t->w, v0 = st_ / t->h, v1 = sb / t->h;
    if (t->flipY) { v0 = 1 - v0; v1 = 1 - v1; }
    setBatch(M_TEX, t, 0, XF_SRC_OVER);
    uint32_t a = (uint32_t)clampv((int)(alpha * 255 + 0.5f), 0, 255), col = a << 24 | 0xFFFFFF;
    if (m.isTranslateScale()) { pushQuad(x0, y0, x1, y1, u0, v0, u1, v1, col); return; }
    float x2, y2, x3, y3; m.map(r, tp, x2, y2); m.map(l, b, x3, y3);       // 2.22.1: gedreht (Karte in Fahrtrichtung)
    verts.push_back({x0, y0, u0, v0, col}); verts.push_back({x2, y2, u1, v0, col}); verts.push_back({x1, y1, u1, v1, col});
    verts.push_back({x0, y0, u0, v0, col}); verts.push_back({x1, y1, u1, v1, col}); verts.push_back({x3, y3, u0, v1, col});
}

void Canvas::drawTextureDisc(const Texture* t, float l, float tp, float r, float b, float cx, float cy, float rad, float deg) {
    if (!t || !t->id || !(r > l) || !(b > tp)) return;
    const Mat& m = st.back().m;
    setBatch(M_TEX, t, 0, XF_SRC_OVER);
    constexpr int N = 32; GfxVertex e[N + 1], mitte{};
    auto ecke = [&](float px, float py, float qx, float qy) {             // Ort p auf der Seite zeigt den Bildpunkt von q
        GfxVertex v{}; m.map(px, py, v.x, v.y);
        v.u = (qx - l) / (r - l); v.v = (qy - tp) / (b - tp); if (t->flipY) v.v = 1 - v.v; v.c = 0xFFFFFFFFu; return v;
    };
    mitte = ecke(cx, cy, cx, cy);
    const float d = deg * (float)M_PI / 180;
    for (int i = 0; i <= N; i++) {
        const float w = (float)(i % N) * 2 * (float)M_PI / N;
        e[i] = ecke(cx + rad * std::cos(w + d), cy + rad * std::sin(w + d), cx + rad * std::cos(w), cy + rad * std::sin(w));
    }
    for (int i = 0; i < N; i++) { verts.push_back(mitte); verts.push_back(e[i]); verts.push_back(e[i + 1]); }
}

void Canvas::drawShadowRRect(float l, float t, float r, float b, float rad, float blur, float dx, float dy, uint32_t color) {
    const Mat& m = st.back().m;
    float sc = std::sqrt(std::fabs(m.a * m.d - m.b * m.c));
    float sigma = blur > 0 ? (0.57735f * blur + 0.5f) * sc : 0;
    float x0, y0, x1, y1; m.map(l + dx, t + dy, x0, y0); m.map(r + dx, b + dy, x1, y1);
    flush();
    setBatch(M_SHADOW, nullptr, 0, XF_SRC_OVER);
    { float rc[4] = {x0, y0, x1, y1}, sg[2] = {sigma, std::min(rad * sc, std::min(x1 - x0, y1 - y0) / 2)};
      opF(O_UF, g.uRect, rc, 4); opF(O_UF, g.uSig, sg, 2); }
    float e = sigma * 3 + 1;
    pushQuad(x0 - e, y0 - e, x1 + e, y1 + e, 0, 0, 0, 0, premul(color));
    flush();
}

// ------------------------------------------------------------------ Text
void Canvas::layout(const char* s, const TextStyle& ts, std::vector<uint32_t>& cp, std::vector<const Font*>& fs, std::vector<int>& gs, std::vector<float>& adv) {
    utf8Decode(s, cp);
    fs.resize(cp.size()); gs.resize(cp.size()); adv.resize(cp.size());
    for (size_t i = 0; i < cp.size(); i++) {
        const Font* f = nullptr; int gid = 0;
        if (ts.face) ts.face->lookup(cp[i], f, gid);
        fs[i] = f; gs[i] = gid;
        adv[i] = f ? f->advance(gid) * ts.size / f->upem + ts.spacing : 0;
    }
}

float Canvas::measureText(const char* s, const TextStyle& ts) {
    layout(s, ts, cps, fts, gids, advs);
    float w = 0; for (float a : advs) w += a;
    return w * ts.scaleX;
}

void Canvas::textBounds(const char* s, const TextStyle& ts, float& l, float& t, float& r, float& b) {
    layout(s, ts, cps, fts, gids, advs);
    float x = ts.spacing / 2; bool any = false;
    l = t = r = b = 0;
    for (size_t i = 0; i < cps.size(); i++) {
        float x0, y0, x1, y1;
        if (fts[i] && gids[i] && fts[i]->box(gids[i], x0, y0, x1, y1)) {
            float sc = ts.size / fts[i]->upem;
            float L = x + x0 * sc, R = x + x1 * sc, T = -y1 * sc, B = -y0 * sc;
            if (!any) { l = L; r = R; t = T; b = B; any = true; }
            else { l = std::min(l, L); r = std::max(r, R); t = std::min(t, T); b = std::max(b, B); }
        }
        x += advs[i];
    }
    if (any) { l = std::floor(l); t = std::floor(t); r = std::ceil(r); b = std::ceil(b); }
}

void Canvas::drawText(const char* s, float x, float y, const TextStyle& ts, uint32_t color) {
    if (!s || !*s || !ts.face) return;
    layout(s, ts, cps, fts, gids, advs);
    float w = 0; for (float a : advs) w += a;
    if (ts.align == AL_CENTER) x -= w / 2; else if (ts.align == AL_RIGHT) x -= w;
    const Mat& m = st.back().m;
    float sx = ts.size * std::fabs(m.a), sy = ts.size * std::fabs(m.d);
    uint32_t pm = premul(color);
    float pen = x + ts.spacing / 2;
    bool batched = false;
    for (size_t i = 0; i < cps.size(); i++) {
        if (fts[i] && gids[i]) {
            float dx, dy; m.map(pen, y, dx, dy);
            float fx = std::floor(dx); int sub = (int)std::lround((dx - fx) * 4);
            if (sub == 4) { fx += 1; sub = 0; }
            float iy = std::floor(dy + 0.5f);
            const GlyphSlot* gsl = g.atlas.get(fts[i], gids[i], sx, sy, sub);
            if (!gsl) {   // Atlas voll: zeichnen, leeren, erneut
                flush(); g.clearAtlas();
                gsl = g.atlas.get(fts[i], gids[i], sx, sy, sub);
            }
            if (gsl && !gsl->empty) {
                if (!batched) { setBatch(M_GLYPH, g.atlasTex.get(), 0, XF_SRC_OVER); batched = true; }
                float S = (float)GlyphAtlas::SIZE;
                float L = fx + gsl->left, T = iy + gsl->top;
                pushQuad(L, T, L + gsl->w, T + gsl->h, gsl->x / S, gsl->y / S, (gsl->x + gsl->w) / S, (gsl->y + gsl->h) / S, pm);
            }
        }
        pen += advs[i];
    }
}

std::string Canvas::cut(const char* s, float maxW, const TextStyle& ts) {
    if (measureText(s, ts) <= maxW) return s;
    float ell = measureText("…", ts);
    std::vector<uint32_t> cp; utf8Decode(s, cp);
    std::string out;
    float w = 0;
    layout(s, ts, cps, fts, gids, advs);
    size_t n = 0;
    for (; n < cp.size(); n++) { if (w + advs[n] > maxW - ell) break; w += advs[n]; }
    for (size_t i = 0; i < n; i++) out += utf8Encode(cp[i]);
    return out + "…";
}

}  // namespace k706
