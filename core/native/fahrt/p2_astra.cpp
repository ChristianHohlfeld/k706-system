// Astras Weltprofil als Kern-ShaderExtension, siehe p2_astra.h. Die GLSL-Formeln sind aus
// astra-look/Shader/Welt.vert und Welt.frag übernommen (Namen angepasst, Abweichungen in p2_astra.h).
#include "p2_astra.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "kern/core/base.h"
#include "kern/gfx/gl.h"
#include "kern/gfx/renderer.h"
#include "p2_welt.h"

using namespace kern;

namespace p2 {
namespace {

constexpr u32 kUnitWall = 8, kUnitRoad = 9, kUnitSky = 10, kUnitSun = 11;   // Kern belegt 0-5 und 7
constexpr u32 kTex2D = 0x0DE1, kWrapS = 0x2802, kWrapT = 0x2803, kMag = 0x2800, kMin = 0x2801, kLinear = 0x2601,
              kLinMipLin = 0x2703, kRepeat = 0x2901, kClamp = 0x812F, kRgba = 0x1908, kRgba8 = 0x8058, kR8 = 0x8229,
              kRed = 0x1903, kUByte = 0x1401;

const ExtensionAttribute kAttr[] = {{"astra_info", 4, "aInfo"}};
const char* const kKeys[] = {"astra_feld", "astra_feld_x", "astra_feld_y", "astra_feld_m"};

// Uniforms, deren Werte aus dem Profil kommen: Astra-Name (ohne u), Anzahl Zahlen.
struct Feld { const char* name; int n; };
const Feld kFelder[] = {{"Wall", 3}, {"SunWall", 3}, {"Roof", 3}, {"Edge", 3}, {"Glass", 3}, {"Lit", 3}, {"Trim", 3},
                        {"Road", 3}, {"Paint", 3}, {"Walk", 3}, {"Ground", 3}, {"Lip", 3}, {"Line", 3}, {"Spec", 3},
                        {"Red", 3}, {"FogColor", 3}, {"Module", 2}, {"Fog", 2}, {"Light", 4}, {"Pane", 4}, {"Rim", 4},
                        {"Lane", 4}, {"Wet", 4}, {"Fx", 4}, {"Sun", 3}, {"Accent", 4}, {"Detail", 4}};

// kOptVertexSchlank: Astras Welt liegt in Weltkoordinaten (keine Instanzen, kein Skinning). Kerns Instanz-Attribute
// werden als Einheitswerte eingesetzt, der Skinning-Zweig entfällt, und Normale/Farbe/Deckkraft (von Astras Farbe nicht
// gelesen) gehen in lokale Variablen statt in Varyings. Gleiche Positionen, gleiche gelesene Werte -> gleiches Bild.
const char* kVertSchlank = R"GLSL(
#define uSkinEnabled 0
#define iModel0 vec4(1., 0., 0., 0.)
#define iModel1 vec4(0., 1., 0., 0.)
#define iModel2 vec4(0., 0., 1., 0.)
#define iModel3 vec4(0., 0., 0., 1.)
#define iNormal0 vec3(1., 0., 0.)
#define iNormal1 vec3(0., 1., 0.)
#define iNormal2 vec3(0., 0., 1.)
#define iTint vec4(1.)
vec3 p2FreiN, p2FreiC;
float p2FreiO;
#define vNormal p2FreiN
#define vColor p2FreiC
#define vOpacity p2FreiO
)GLSL";

const char* kVertDecl = R"GLSL(
uniform vec3 uASun;
uniform vec2 uAModule;
uniform vec4 uALight;
uniform vec3 uACam;
flat out highp vec4 vAInfo;
out highp vec2 vACoord;
out mediump vec2 vALight;
)GLSL";

// Nach Kerns Standard-Varyings, vor gl_Position = uViewProjection * p.
const char* kVert = R"GLSL(
  vAInfo = aInfo;
  vACoord = p.xy;
  vALight = vec2(max(dot(aNormal, uASun), 0.), 1.);
  int aArt = int(aInfo.w + .5);
  if (aArt == 0) {
    // Himmelszylinder um die Kamera (Weltazimut fest, nur verschoben)
    p = vec4(aPosition + uACam, 1.);
    vWorld = p.xyz;
  } else if (aArt == 5 && aInfo.z > .5) {
    // P2 kOptBodenHimmel: ferner Boden wandert in x/y mit der Kamera (Fläche = Grundriss des Himmelszylinders)
    p.xy += uACam.xy;
    vWorld = p.xyz;
    vACoord = p.xy;
  } else if (aArt == 1) {
    // Lokale, pro Fassade ganzzahlige Fensterteilung. Kein instabiler Frame-Hash. (Astra)
    vec2 st = aUV / max(aInfo.xy, vec2(.01));
    vec2 count = max(vec2(1.), floor(aInfo.xy / uAModule * vec2(.8 + .41 * aInfo.z, .92 + .16 * aInfo.z) + .5));
    vec2 phase = floor(vec2(aInfo.z * 8., fract(aInfo.z * 17.) * 8.));
    vACoord = (st * count + phase) * .125;
    vALight.y = 1. + (aInfo.z - .5) * uALight.z + (st.y - .5) * uALight.w;
  }
)GLSL";

// kOptMediump: Astras Referenzshader rechnet mit "precision mediump float" (Ausnahmen highp wie dort).
const char* kFragMediump = R"GLSL(
precision mediump float;
precision mediump sampler2D;
)GLSL";
// Ende der Astra-Deklarationen: Kern-Code danach wieder highp. kOptFrueheTiefe: Kerns Alpha-Test
// "if (alpha < uAlphaCutoff) discard;" ist bei Astras deckenden Flächen nie wirksam (Kern setzt den Schwellwert nur
// für AlphaMode::mask), verhindert aber auf Mali frühe Tiefe und Forward Pixel Kill. Er wird zur leeren Anweisung.
const char* kFragEndeHighp = "precision highp float;\nprecision highp sampler2D;\n";
const char* kFragOhneDiscard = "#define discard\n";

const char* kFragDecl = R"GLSL(
flat in highp vec4 vAInfo;
in highp vec2 vACoord;
in mediump vec2 vALight;
uniform sampler2D tAWall, tARoad, tASky, tASun;
uniform highp vec4 uAShadowUV;
uniform highp vec2 uAFog;
uniform vec3 uAFogColor;
uniform highp vec4 uALight;
uniform vec3 uAWall, uASunWall, uARoof, uAEdge, uAGlass, uALit, uATrim;
uniform vec3 uARoad, uAPaint, uAWalk, uAGround, uALip, uALine, uASpec, uARed;
uniform vec4 uAPane, uARim, uALane, uAWet, uADetail, uAAccent, uAFx;
uniform vec3 uAQuality;
uniform float uASpeed;
float aBand(float dist, float width, float aa) {
  return clamp((width - dist) / aa + .5, 0., 1.) * min(1., width * 2. / aa);
}
// Himmelsfarbe in Blickrichtung (gleiche Abbildung wie der Zylinder: V = (Höhe/Radius + 0,12) / 0,96)
vec3 aHimmel(highp vec3 d) {
  highp float u = atan(d.x, d.y) * .15915494 + .5;
  highp float v = (d.z / max(length(d.xy), 1e-3) + .12) / .96;
  return textureLod(tASky, vec2(u, clamp(v, .02, .97)), 0.).rgb;
}
vec3 astraFarbe() {
  int k = int(vAInfo.w + .5);
  highp float depth = 1. / gl_FragCoord.w;
  float fog = smoothstep(uAFog.x, uAFog.y, depth);
  vec3 c;
  if (k == 0) {
    c = texture(tASky, vec2(vUV.x, clamp(vUV.y, .02, .97))).rgb;
    fog = 0.;
  } else if (k == 1) {
    float shade = vALight.x;
    c = mix(uAWall, uASunWall, shade) * vALight.y;
    vec2 delta = min(vUV, vAInfo.xy - vUV);
    vec2 aa = max(fwidth(vUV), vec2(.001));
    float edge = max(aBand(delta.x, uARim.x, aa.x), aBand(delta.y, uARim.x, aa.y));
    float soc = aBand(vUV.y, uARim.z, aa.y);
    float nearFade = 1. - smoothstep(.26, .96, fog);
    if (uAQuality.z > .5) {
      vec4 win = texture(tAWall, vACoord, uADetail.z * (1. - uASpeed));
      float strength = nearFade * (1. - soc) * smoothstep(.85, 1.8, vAInfo.x);
      c = mix(c, uAGlass, win.r * uAPane.x * strength);
      c = mix(c, uALit, min(1., win.g * uAPane.y * strength));
      c += uAEdge * (win.b * uAPane.z + win.a * uAPane.w) * strength;
      if (uADetail.x > .0 && uAQuality.y > .5) {
        float phase = abs(fract(vACoord.x * 4.) - .5);
        float y = abs(vUV.y - 2.95);
        float power = clamp(1. - phase * 4., 0., 1.) * uADetail.x * strength;
        float core = aBand(y, .071, aa.y);
        c += uALit * power * (.92 * core + .28 * max(0., 1. - y * 1.41));
      }
    }
    c = mix(c, uATrim, soc * uARim.w);
    float rail = aBand(abs(vAInfo.y - vUV.y - .29), .093, aa.y);
    float skirt = aBand(abs(vUV.y - uARim.z - .22), .05, aa.y);
    c = mix(c, uALit, min(1., (rail + .61 * skirt) * nearFade * uAAccent.x));
    float belt = aBand(abs(vUV.y - uARim.z), uARim.x, aa.y);
    c = mix(c, uAEdge, clamp((edge + .62 * belt) * nearFade * uARim.y, 0., 1.));
  } else if (k == 2) {
    c = uARoof * (uALight.x + vALight.x * uALight.y);
  } else {
    float sun = 1.;
    if (uAQuality.x > .5 && uAFx.z > .0) {
      highp vec2 uv = vACoord * uAShadowUV.xy + uAShadowUV.zw;
      vec2 side = min(uv, 1. - uv);
      float cover = clamp(min(side.x, side.y) * 20., 0., 1.);
      sun -= cover * (1. - texture(tASun, uv).r) * uAFx.z;
    }
    float lighting = uALight.x + uALight.y * sun;
    if (k == 7) {
      c = uARoad * lighting;
    } else if (k == 3) {
      highp float halfW = max(vAInfo.x, .25);
      highp float side = halfW - abs(vUV.x);
      float aa = max(fwidth(side), .0005);
      float fade = 1. - smoothstep(.08, .98, fog);
      float pulse = uASpeed * uAFx.w;
      c = uARoad * lighting;
      if (uAQuality.y > .5) {
        highp vec2 st = vec2(.5 + .5 * vUV.x / halfW, vUV.y / 11.);
        vec4 pat = texture(tARoad, st);
        float shine = .38 + .62 * smoothstep(1.7, 10., depth);
        float sheen = smoothstep(3., 34., depth);
        c += uASpec * uADetail.w * sheen * sheen * fade;
        c += vec3((pat.r - .5) * uAWet.x * (1. - .38 * uASpeed));
        c += (uASpec * (pat.g * uAWet.y + pat.a * uAWet.w) + uARed * pat.b * uAWet.z) * fade * shine * (.68 + .32 * sun) * (1. + pulse * .45);
      }
      float glow = max(0., 1. - side * 1.28);
      c += uALip * (glow * glow) * uAAccent.y * fade * .22;
      c = mix(c, uALine, aBand(abs(side - .32), uALane.z, aa) * uALane.w * fade);
      vec3 lip = uALip;
      if (uADetail.y > .0 && uAQuality.z > .5) {
        float phase = abs(fract(vUV.y * .125) - .5);
        float f = aBand(phase, .196, max(fwidth(vUV.y) * .125, .001));
        lip = mix(uALip, uALine, uADetail.y * f);
      }
      c = mix(c, lip, clamp(aBand(side, uALane.x, aa) * uALane.y * (1. + pulse) * fade, 0., 1.));
    } else if (k == 4) {
      c = uAWalk * lighting;
      float d = min(vUV.x, vAInfo.x - vUV.x);
      float aa = max(fwidth(vUV.x), .001);
      c *= 1. - uAAccent.z * smoothstep(.31, 1., vUV.x / max(vAInfo.x, .01));
      c += uALip * max(0., 1. - d) * (.14 * uAAccent.y);
      c = mix(c, uALip, aBand(vUV.x, .052, aa) * .58);
      if (uAFx.y > .0 && uAQuality.z > .5) {
        vec2 seam = abs(fract(vUV * .5 + .5) - .5) * 2.;
        vec2 w = max(fwidth(vUV), vec2(.001));
        c += uAEdge * uAFx.y * max(aBand(seam.x, .016, w.x), aBand(seam.y, .016, w.y));
      }
    } else if (k == 5) {
      // P2: Wasser (aInfo.x = 1) aus Astras Glasfarbe abgeleitet, Flächenklassen sind bei Astra nicht gestaltet
      c = (vAInfo.x > .5 ? mix(uAGround, uAGlass, .7) : uAGround) * lighting;
      if (uAAccent.w > 0. && uAQuality.z > .5) {
        vec2 d = abs(fract(vACoord * .25 + .5) - .5) * 4.;
        vec2 w = max(fwidth(vACoord), vec2(.001));
        c = mix(c, uAEdge, uAAccent.w * max(aBand(d.x, .034, w.x), aBand(d.y, .034, w.y)));
      }
    } else {
      c = uAPaint * (.81 + .19 * sun);
    }
  }
  c = mix(c, uAFogColor, fog);
  // P2: Endzone 85-100 % Nebel -> Himmelsfarbe derselben Blickrichtung (kein Aufpoppen ferner Silhouetten)
  if (fog > .85) c = mix(c, aHimmel(vWorld - uEye), smoothstep(.85, 1., fog));
  if (uAFx.x > .0 && uAQuality.z > .5) c *= 1. - uAFx.x * mod(floor(gl_FragCoord.y), 2.);
  return clamp(c, 0., 1.);
}
)GLSL";

// Astra: fertige Displayfarben, keine weitere Beleuchtung, kein Tonemapping, keine Farbkorrektur.
const char* kSurface = R"GLSL(
#ifndef KERN_GEOMETRY_PASS
  {
    vec3 aFarbe = astraFarbe();
    outColor = vec4(aFarbe, 1.);
    outHdr = vec4(aFarbe, 1.);
    outAo = vec4(0., 0., 0., 1.);
    return;
  }
#endif
)GLSL";

// Prüfstand (nur Host, P2_ZAEHLEN=1): jedes Fragment, das den Tiefentest besteht, addiert 1/255 in Rot.
// Ergibt die Zahl der Fragmente, die der Fragment-Shader rechnen müsste (Obergrenze; Malis Forward Pixel Kill kann
// verdeckte, bereits angenommene Fragmente noch verwerfen).
const char* kSurfaceZaehlen = R"GLSL(
#ifndef KERN_GEOMETRY_PASS
  {
    outColor = vec4(1. / 255., 0., 0., 1.);
    outHdr = outColor;
    outAo = vec4(0., 0., 0., 1.);
    return;
  }
#endif
)GLSL";

bool zaehlen() {
  static const bool z = std::getenv("P2_ZAEHLEN") != nullptr;
  return z;
}

u32 tabelle(const std::vector<uint8_t>& d, int w, int h) {
  const u32 t = gl::createTexture();
  gl::activeTexture(gl::TEXTURE0);
  gl::bindTexture(kTex2D, t);
  gl::texImage2D(kTex2D, 0, static_cast<i32>(kRgba8), w, h, kRgba, kUByte, d.data(), static_cast<u32>(d.size()));
  gl::texParameteri(kTex2D, kWrapS, static_cast<i32>(kRepeat));
  gl::texParameteri(kTex2D, kWrapT, static_cast<i32>(kRepeat));
  gl::texParameteri(kTex2D, kMag, static_cast<i32>(kLinear));
  gl::texParameteri(kTex2D, kMin, static_cast<i32>(kLinMipLin));
  gl::generateMipmap(kTex2D);
  gl::bindTexture(kTex2D, 0);
  return t;
}

}  // namespace

Span<const ExtensionAttribute> AstraWelt::attributes() const { return {kAttr, 1}; }
Span<const char* const> AstraWelt::material_keys() const { return {kKeys, 4}; }
const char* AstraWelt::vertex_declarations() const {
  vert_decl_ = std::string(optimierung() & kOptVertexSchlank ? kVertSchlank : "") + kVertDecl;
  return vert_decl_.c_str();
}
const char* AstraWelt::vertex() const { return kVert; }
const char* AstraWelt::fragment_declarations() const {
  const int o = optimierung();
  frag_decl_ = std::string(o & kOptMediump ? kFragMediump : "") + kFragDecl + (o & kOptMediump ? kFragEndeHighp : "") +
               (o & kOptFrueheTiefe ? kFragOhneDiscard : "");
  return frag_decl_.c_str();
}
const char* AstraWelt::fragment_surface() const { return zaehlen() ? kSurfaceZaehlen : kSurface; }

bool AstraWelt::schattenfeld_aktiv() const {
  const float* fx = t_ ? t_->w("Fx", 4) : nullptr;
  return stufe_ >= 3 && fx && fx[2] > 0;
}

void AstraWelt::bind(const Program& p) {
  loc_.clear();
  for (const Feld& f : kFelder) {
    const std::string n = std::string("uA") + f.name;
    loc_.push_back({f.name, p.location(n.c_str())});
  }
  l_cam_ = p.location("uACam");
  l_speed_ = p.location("uASpeed");
  l_quality_ = p.location("uAQuality");
  l_shadow_uv_ = p.location("uAShadowUV");
  l_tw_ = p.location("tAWall");
  l_tr_ = p.location("tARoad");
  l_ts_ = p.location("tASky");
  l_tsun_ = p.location("tASun");
}

bool AstraWelt::profil(const Thema& t) {
  freigeben();
  kopie_ = t;
  t_ = &kopie_;
  if (!t.tabelle[0] || !t.tabelle[1] || !t.tabelle[2]) return fail("Astra-Profil ohne Tabellen");
  tex_[0] = tabelle(*t.tabelle[0], 256, 256);
  tex_[1] = tabelle(*t.tabelle[1], 256, 256);
  tex_[2] = tabelle(*t.tabelle[2], 1536, 192);
  const std::vector<uint8_t> w(4, 255);
  weiss_ = tabelle(w, 1, 1);   // ohne gültiges Lichtfeld: vollständig weiß (SPEZ 3)
  stufe_ = t.welt_stufe;
  return true;
}

void AstraWelt::freigeben() {
  for (u32& t : tex_) if (t) { gl::deleteTexture(t); t = 0; }
  if (weiss_) { gl::deleteTexture(weiss_); weiss_ = 0; }
  gebunden_feld_ = ~0u;
}

void AstraWelt::frame_uniforms(UniformCache& c, const Renderer&) {
  if (!t_) return;
  if (zaehlen()) { gl::enable(gl::BLEND); gl::blendFunc(gl::ONE, gl::ONE); }
  if (optimierung() & kOptReihenfolge) gl::depthFunc(gl::LESS);   // gehört zur umgekehrten Dreiecksfolge (p2_welt.cpp)
  for (size_t i = 0; i < loc_.size(); ++i) {
    const float* v = t_->w(loc_[i].name, kFelder[i].n);
    if (!v || !loc_[i].loc) continue;
    switch (kFelder[i].n) {
      case 2: c.set_vec2(loc_[i].loc, v[0], v[1]); break;
      case 3: c.set_vec3(loc_[i].loc, {v[0], v[1], v[2]}); break;
      default: c.set_vec4(loc_[i].loc, {v[0], v[1], v[2], v[3]}); break;
    }
  }
  c.set_vec3(l_cam_, cam_);
  // SPEZ 4: q = smoothstep(25, 130, v) aus dem geglätteten Tempo (die Messfahrt liefert schon ein glattes Profil)
  const float x = std::clamp((kmh_ - 25.f) / 105.f, 0.f, 1.f);
  c.set_float(l_speed_, x * x * (3 - 2 * x));
  // SPEZ 5: Stufe 3 = 1/1/1, 2 = 0/1/1, 1 = 0/0/1, 0 = 0/0/0
  c.set_vec3(l_quality_, {stufe_ >= 3 ? 1.f : 0.f, stufe_ >= 2 ? 1.f : 0.f, stufe_ >= 1 ? 1.f : 0.f});
  c.set_int(l_tw_, kUnitWall);
  c.set_int(l_tr_, kUnitRoad);
  c.set_int(l_ts_, kUnitSky);
  c.set_int(l_tsun_, kUnitSun);
  gl::activeTexture(gl::TEXTURE0 + kUnitWall);
  gl::bindTexture(kTex2D, tex_[0]);
  gl::activeTexture(gl::TEXTURE0 + kUnitRoad);
  gl::bindTexture(kTex2D, tex_[1]);
  gl::activeTexture(gl::TEXTURE0 + kUnitSky);
  gl::bindTexture(kTex2D, tex_[2]);
  gl::activeTexture(gl::TEXTURE0 + kUnitSun);
  gl::bindTexture(kTex2D, weiss_);
  gl::activeTexture(gl::TEXTURE0);
  gebunden_feld_ = 0;
  c.set_vec4(l_shadow_uv_, {0, 0, 0.5f, 0.5f});
}

void AstraWelt::material_uniforms(UniformCache& c, const Material&, const i32* p) {
  if (!t_) return;
  const u32 feld = static_cast<u32>(p[0]);
  if (feld != gebunden_feld_) {
    gl::activeTexture(gl::TEXTURE0 + kUnitSun);
    gl::bindTexture(kTex2D, feld ? feld : weiss_);
    gl::activeTexture(gl::TEXTURE0);
    gebunden_feld_ = feld;
  }
  if (feld && p[3] > 0) {
    const float s = 1.f / static_cast<float>(p[3]);
    c.set_vec4(l_shadow_uv_, {s, s, -static_cast<float>(p[1]) * s, -static_cast<float>(p[2]) * s});
  } else {
    c.set_vec4(l_shadow_uv_, {0, 0, 0.5f, 0.5f});   // Mitte der weißen Textur: kein Schatten
  }
}

uint32_t AstraWelt::feld_hochladen(const uint8_t* r8, int n, bool mit_mips) {
  const u32 t = gl::createTexture();
  gl::activeTexture(gl::TEXTURE0);
  gl::bindTexture(kTex2D, t);
  // Standard-Zeilenausrichtung 4: Stufen ab 4 Texel Breite passen, 2x2 und 1x1 bekommen 4-Byte-Zeilen.
  int lvl = 0;
  size_t off = 0;
  for (int m = n; m >= 1; m /= 2, ++lvl) {
    if (lvl > 0 && !mit_mips) break;
    if (m >= 4) {
      gl::texImage2D(kTex2D, lvl, static_cast<i32>(kR8), m, m, kRed, kUByte, r8 + off, static_cast<u32>(m * m));
    } else {
      uint8_t z[16] = {};
      for (int y = 0; y < m; ++y) for (int x = 0; x < m; ++x) z[y * 4 + x] = r8[off + static_cast<size_t>(y) * m + x];
      gl::texImage2D(kTex2D, lvl, static_cast<i32>(kR8), m, m, kRed, kUByte, z, static_cast<u32>(4 * m));
    }
    off += static_cast<size_t>(m) * m;
  }
  gl::texParameteri(kTex2D, kWrapS, static_cast<i32>(kClamp));
  gl::texParameteri(kTex2D, kWrapT, static_cast<i32>(kClamp));
  gl::texParameteri(kTex2D, kMag, static_cast<i32>(kLinear));
  gl::texParameteri(kTex2D, kMin, static_cast<i32>(mit_mips ? kLinMipLin : kLinear));
  gl::bindTexture(kTex2D, 0);
  return t;
}

void AstraWelt::feld_freigeben(uint32_t t) { if (t) gl::deleteTexture(t); }

}  // namespace p2
