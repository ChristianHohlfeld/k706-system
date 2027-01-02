// Astras Weltprofil als Kern-ShaderExtension, siehe p2_astra.h. Lauf 5: zwei Varianten des Fragmentprogramms nach
// Astras abgenommenem Entwurf v5 - FLÄCHE (Violett, Flutlicht: P3.1 §5/§6) und VEKTOR (P3.2 §3, Mesh.frag).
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

// Uniforms, deren Werte aus dem Profil kommen: Name im Theme (welt.<Name>) = Uniform ohne "uA", Anzahl Zahlen.
struct Feld { const char* name; int n; };
const Feld kFelder[] = {{"Fog", 3}, {"Road", 3}, {"Front", 3}, {"Walk", 3}, {"Curb", 3}, {"Rim", 3}, {"Edge", 3}, {"Lamp", 3},
                        {"Paint", 3}, {"Glass", 3}, {"Wall", 3}, {"Wall2", 3}, {"Green", 3}, {"Water", 3}, {"Lit", 3},
                        {"Nebel", 4}, {"Modul", 4}, {"Sun", 3}, {"Base", 3}, {"Ink", 3}};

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
uniform vec4 uAModul;
uniform vec3 uACam;
uniform float uATiefe;   // Projektion, Spalte 3, Zeile z
flat out highp vec4 vAInfo;
out highp vec2 vACoord;
out mediump vec2 vALight;
)GLSL";

// Nach Kerns Standard-Varyings, vor gl_Position = uViewProjection * p. Für beide Varianten (Fläche, Vektor).
// Alles hier hängt nur an festen Vertexdaten (Position, Fassaden-UV, Breite/Höhe, stabiler Gebäude-Seed) - nie an
// der Kamera, der Zeit oder der Lade-Reihenfolge.
const char* kVert = R"GLSL(
  vAInfo = aInfo;
  vACoord = p.xy;
  vALight = vec2(0.);
  int aArt = int(aInfo.w + .5);
  if (aArt == 0) {
    // Himmelszylinder um die Kamera (Weltazimut fest, nur verschoben)
    p = vec4(aPosition + uACam, 1.);
    vWorld = p.xyz;
  } else if (aArt == 5 && aInfo.z > .5) {
    // kOptBodenHimmel: ferner Boden wandert in x/y mit der Kamera (Fläche = Grundriss des Himmelszylinders)
    p.xy += uACam.xy;
    vWorld = p.xyz;
    vACoord = p.xy;
  } else if (aArt == 1) {
    // Feste Lichtseite: Wandnormale gegen die waagerechte Lichtrichtung (P3.1 §5).
    vALight.x = dot(aNormal.xy, normalize(uASun.xy + vec2(1e-5, 0.)));
    // Fensterraster: ganze Spalten über die Fassadenbreite, ganze Geschosse über der Erdgeschosszone (nur bei
    // genügend Fassadenhöhe); Phase im 8x8-Muster aus dem Gebäude-Seed.
    float eg = aInfo.y >= uAModul.z + 2.2 ? uAModul.z : 0.;
    vec2 feld = vec2(max(aInfo.x, .01), max(aInfo.y - eg, .01));
    vec2 zahl = max(vec2(1.), floor(feld / uAModul.xy + .5));
    vec2 phase = floor(vec2(aInfo.z * 8., fract(aInfo.z * 17.) * 8.));
    vACoord = (vec2(aUV.x, aUV.y - eg) / feld * zahl + phase) * .125;
    vALight.y = eg;
  } else if (aArt == 3) {
    // Vertrag mit der Geometrie (Lauf 5): aInfo.y / aInfo.z = Randunterdrückung links / rechts (0..1, weich)
    vALight = aInfo.yz;
  }
  // K706 2.22.1: Lage relativ zum Auge statt uViewProjection * p (Kern hängt diese Zeile an, sie wird nicht erreicht).
  // Der Ursprung der Welt liegt bis ~4 km entfernt: in uViewProjection * p heben sich zwei große Zahlen auf, es bleiben
  // rund 0,5 mm Rundungsfehler. Geteilt durch 2 * near ergibt das im Tiefenpuffer mehr als die 0,5 mm Höhenstufe der
  // Straßen: bei near 0,42 m (Vektor) verdeckten sich Straßenkanten an Kreuzungen für ein bis zwei Bilder. So bleibt
  // der Fehler bei ~1e-7 der Entfernung zum Auge. Spalten 0-2 der Matrix hängen nicht vom Ort der Kamera ab.
  gl_Position = uViewProjection * vec4(p.xyz - uACam, 0.) + vec4(0., 0., uATiefe, 0.);
  return;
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

// FLÄCHE (Violett, Flutlicht) nach Astra P3.1 §5/§6 mit den world-Farben aus v5 Profile.json. Farben sind
// Displaycodes (sRGB / 255) und werden in diesen Werten gemischt; Kern schreibt outColor unverändert (kein
// Tonemapping, keine Gammakurve, RGBA8-Ziel ohne sRGB-Umwandlung).
//   Himmel (0): gebackene Tabelle (Verlauf 0/59/100 %, Sonne an festem Weltazimut, V Strahlen, F Wolkenbänder).
//   Wand (1):   mix(wall, wall2, 0,87 (0,04 + 0,48 seed + 0,18 S)), S = feste Lichtseite; lichtabgewandte Flächen bis
//               55 % glass; Erdgeschosszone bis 3,52 m 42 % glass (ohne Schaufenster: Regel W-0), Leiste 3,36-3,49 m
//               (V edge/lamp, F rim, einzelne Häuser edge); Dachkante 24 % wall2 und 0,10 m rim; Fenster aus der
//               mipgefilterten Maske (R Öffnung -> glass, G aktiv -> lit, B aktiv -> lamp bei V).
//   Dach (2):   Grundfarbe mit 25 % glass.
//   Fahrbahn (3) und Knoten (7): EXAKT dieselbe Belagsfunktion aAsphalt() aus der global verankerten Weltposition;
//               Fahrbahn zusätzlich der Bord am Rand (rim-Kuppe 0,135 m, edge-Saum 0,14-0,195 m, bei V lamp-Saum
//               0,22-0,285 m), je Seite über aInfo.y/.z unterdrückbar. Kein uLip/uLine/uWet, keine roten Reflexe.
//   Gehweg (4): walk mit Plattenfugen alle 2 m entlang der Station. Boden (5): 70 % curb + 30 % glass; Grün, Wasser.
//   Markierung (6): paint.
// Nebel: k = clamp(0,014 + 0,98 smoothstep(1, 1+R, d)); von 1+R bis R+10 m läuft die Farbe in die Himmelsfarbe
// derselben Blickrichtung aus (dahinter verwirft die CPU: nichts poppt auf).
const char* kFragDecl = R"GLSL(
#define MARK_H 3.9
flat in highp vec4 vAInfo;
in highp vec2 vACoord;
in mediump vec2 vALight;
uniform sampler2D tAWall, tAKorn, tASky;
uniform vec3 uAFog, uARoad, uAFront, uAWalk, uACurb, uARim, uAEdge, uALamp, uAPaint, uAGlass, uAWall, uAWall2, uAGreen, uAWater, uALit;
uniform highp vec4 uANebel;
uniform highp vec4 uAAnker;
uniform highp vec4 uARes;
float aBand(highp float dist, float width, highp float aa) {
  return clamp((width - dist) / aa + .5, 0., 1.) * min(1., width * 2. / aa);
}
// Himmelsfarbe in Blickrichtung (gleiche Abbildung wie der Zylinder: V = (Höhe/Radius + 0,12) / 0,96)
vec3 aHimmel(highp vec3 d) {
  highp float u = atan(d.x, d.y) * .15915494 + .5;
  highp float v = (d.z / max(length(d.xy), 1e-3) + .12) / .96;
  return textureLod(tASky, vec2(u, clamp(v, .01, .985)), 0.).rgb;
}
// P3.1 §5 "Fahrbahn ohne Schlieren": p = lokal verankerte XY-Position [m], d = Vorwärtstiefe, cold = uANebel.y.
vec3 aAsphalt(highp vec2 p, highp float d) {
  vec3 base = mix(uAFront, uARoad, smoothstep(3., 27., d));
  base += (texture(tAKorn, p * .125).r - .5) * .028;
  if (uANebel.y > 0.) {
    vec2 q = vec2((gl_FragCoord.x - uARes.z) * uARes.x, 1. - (gl_FragCoord.y - uARes.w) * uARes.y);
    vec2 k = (q - vec2(.504, .493)) / vec2(.088, .53);
    float cone = max(0., 1. - dot(k, k));
    base = mix(base, vec3(.678, .867, .992), uANebel.y * cone * cone);
  }
  return base;
}
vec3 astraFarbe() {
  int k = int(vAInfo.w + .5);
  highp float d = 1. / gl_FragCoord.w;
  vec3 c;
  if (k == 0) return texture(tASky, vec2(vUV.x, clamp(vUV.y, .01, .985))).rgb;
  if (k == 1) {
    float seed = vAInfo.z, eg = vALight.y;
    c = mix(uAWall, uAWall2, .87 * (.04 + .48 * seed + .18 * step(0., vALight.x)));
    c = mix(c, uAGlass, .55 * clamp(-vALight.x, 0., 1.));
    highp float y = vUV.y, oben = vAInfo.y - vUV.y;
    highp float ay = max(fwidth(vUV.y), .001);
    float w = smoothstep(.85, 1.8, vAInfo.x) * clamp((y - eg) / ay, 0., 1.);
    if (w > 0.) {
      vec4 win = texture(tAWall, vACoord);
      c = mix(c, uAGlass, win.r * w);
      c = mix(c, uALit, win.g * w);
      c = mix(c, uALamp, win.b * w * uANebel.z);
    }
    if (eg > 0.) {
      c = mix(c, uAGlass, .42 * clamp((eg - y) / ay + .5, 0., 1.));
      vec3 leiste = uANebel.z > .5 ? (y < 3.445 ? uAEdge : uALamp) : (fract(seed * 7.) > .72 ? uAEdge : uARim);
      c = mix(c, leiste, aBand(abs(y - 3.425), .065, ay));
    } else {
      c = mix(c, uAGlass, .42 * aBand(y, .6, ay));
    }
    c = mix(c, uAWall2, .24 * aBand(oben, .45, ay));
    c = mix(c, uARim, .85 * aBand(oben, .10, ay));
  } else if (k == 2) {
    c = mix(mix(uAWall, uAWall2, .40), uAGlass, .25);
  } else if (k == 6) {
    c = uAPaint;
  } else {
    highp vec2 p = vACoord * uAAnker.xy + uAAnker.zw;
    if (k == 3 || k == 7) {
      c = aAsphalt(p, d);
      if (k == 3) {
        highp float side = vAInfo.x - abs(vUV.x);
        // K706 2.22.6: Markierung nach Astra (World.js): Randlinie 12 cm vor dem Bord, Mitte 3 m je 9 m. Nur wo eine Linie liegt, wird gerechnet.
        highp vec2 q = max(fwidth(vUV), vec2(.0005));
        highp float quer = min(abs(side - .53), abs(vUV.x));
        if (vAInfo.x > MARK_H && quer < .06 + q.x) {
          float strich = side < .9 ? 1. : clamp((1.5 - abs(fract(vUV.y / 9.) - .5) * 9.) / q.y + .5, 0., 1.) * clamp(1.5 - q.y * .28, 0., 1.);
          c = mix(c, uAPaint, aBand(quer, .06, q.x) * strich);
        }
        float frei = 1. - clamp(vUV.x > 0. ? vALight.x : vALight.y, 0., 1.);
        if (frei > 0. && side < .32) {
          highp float aa = q.x;
          highp float x = .285 - side;
          vec3 b = mix(uACurb, uARim, aBand(abs(x - .0675), .0675, aa));
          b = mix(b, uAEdge, aBand(abs(x - .1675), .0275, aa));
          b = mix(b, uALamp, aBand(abs(x - .2525), .0325, aa) * uANebel.z);
          c = mix(c, b, frei * clamp(x / aa + .5, 0., 1.));
        }
      }
    } else if (k == 4) {
      highp float fy = max(fwidth(vUV.y), .001);
      float fuge = aBand(abs(fract(vUV.y * .5 + .5) - .5) * 2., .016, fy);
      c = mix(uAWalk, uANebel.z > .5 ? uACurb : uARim, fuge * (uANebel.z > .5 ? .45 : .35));
    } else {
      c = vAInfo.x > 1.5 ? uAGreen : vAInfo.x > .5 ? uAWater : mix(uACurb, uAGlass, .3);
    }
  }
  c = mix(c, uAFog, clamp(.014 + .98 * smoothstep(1., 1. + uANebel.x, d), 0., 1.));
  highp float e0 = 1. + uANebel.x;
  if (d > e0) c = mix(c, aHimmel(vWorld - uEye), smoothstep(e0, uANebel.x + 10., d));
  return clamp(c, 0., 1.);
}
)GLSL";

// ---------------------------------------------------------------------------------------------------------------
// VEKTOR (Astra P3.2 §3, Referenz/Netz/Mesh.frag): die ganze Welt als Drahtgitter nur aus Linien mit Tiefenverdeckung.
// Jede Fläche schreibt Grundfarbe + Tiefe; die Linien entstehen im selben Durchgang im Fragmentshader (kein zweiter
// Kantenpass, kein Blending). An Kerns Geometrie angepasst:
//   Wand (1):  Fassade = vUV [m] / (Breite, Höhe) -> Umriss (Gebäudekanten, Trauf- und Sockellinie), Geschoss- und
//              Spaltenraster; Rasterzahl und Gewichte aus dem stabilen Gebäude-Seed (aInfo.z), nie aus der Kamera.
//   Dach (2), Himmel (0): Grundfarbe. Die Dachkontur zeichnet die Wand-Oberkante.
//   Fahrbahn (3) / Knoten (7): Raster in global verankerten Weltmetern (uAAnker), Fahrbahn zusätzlich die Randlinie
//              aus dem Querabstand, je Seite unterdrückbar (vALight = aInfo.yz). Knoten nie mit Randlinie.
//   Gehweg (4): Raster + Bordlinien an beiden Rändern. Boden (5): Raster; Wasser ohne Raster (Design offen).
//   Markierung (6): Linienfarbe (nur von der Geometrie gelieferte Markierungen, Regel W-0).
// fwidth wird VOR der periodischen Abbildung genommen; Ausblendbereiche und Distanzgewicht wie in Mesh.frag.
const char* kFragDeclVektor = R"GLSL(
#define MARK_H 3.9
flat in highp vec4 vAInfo;
in highp vec2 vACoord;
in mediump vec2 vALight;
uniform vec3 uABase, uAInk;
uniform highp vec4 uAAnker;
float aRod(float x, float halfW, float footprint) {
  float f = max(footprint, .00001);
  float d = abs(x) / f, r = halfW / f;
  return (1. - smoothstep(max(0., r - .64), max(.60, r) + .64, d)) * min(1., 1.8 * r);
}
float aRepeat(highp float u, float period, float r, highp float f) {
  highp float d = fract(u / period + .5) - .5;
  return aRod(d * period, r, f) * (1. - smoothstep(.20, .60, f / period));
}
vec3 astraFarbe() {
  int k = int(vAInfo.w + .5);
  highp float z = 1. / gl_FragCoord.w;
  float a = 0.;
  if (k == 1) {
    highp vec2 uv = vUV / max(vAInfo.xy, vec2(.01));
    float m = floor(vAInfo.z * 13.);
    float m3 = m - 3. * floor(m / 3.), m2 = m - 2. * floor(m * .5);
    vec2 freq = clamp(floor(vAInfo.xy / vec2(m2 > .5 ? 3.65 : 2.9, 3.45) + .5), vec2(1.), vec2(127.));
    highp vec2 fw = max(fwidth(uv), vec2(.000001));
    highp vec2 d = min(uv, 1. - uv) / fw;
    highp vec2 gap = fw * freq;
    highp vec2 cell = abs(fract(uv * freq + .5) - .5) / gap;
    vec2 w = (1. - smoothstep(vec2(0.), vec2(1.05), cell)) * (1. - smoothstep(vec2(.125), vec2(.40), gap));
    float first = 1. - smoothstep(0., 1.09, abs(uv.y * freq.y - 1.) / gap.y);
    float edge = 1. - smoothstep(0., 1.5, min(d.x, d.y));
    float band = (1. - smoothstep(0., 1.14, abs(uv.y * freq.y - .85) / gap.y)) * (1. - smoothstep(.04, .11, gap.y));
    a = max(edge * .91, max(max(first * .87, band * .56), max(w.x * (m3 == 1. ? .57 : .37), w.y * (m3 == 0. ? .66 : .39))));
  } else if (k == 6) {
    a = 1.;
  } else if (k >= 3) {
    highp vec2 p = vACoord * uAAnker.xy + uAAnker.zw;
    highp vec2 f = fwidth(p);
    if (k == 3 || k == 7) {
      a = max(aRepeat(p.x, 3., .015, f.x), aRepeat(p.y, 3., .015, f.y)) * .235;
      if (k == 3) {
        highp float fx = fwidth(vUV.x);
        highp float side = vAInfo.x - abs(vUV.x);
        float frei = 1. - clamp(vUV.x > 0. ? vALight.x : vALight.y, 0., 1.);
        a = max(a, aRod(side - .07, .060, fx) * frei);
        highp float fy = fwidth(vUV.y);
        if (vAInfo.x > MARK_H && abs(vUV.x) < .08 + 1.3 * fx)   // K706 2.22.6: Mittellinie 3 m je 9 m nach Mesh.frag, nur wo sie liegt
          a = max(a, aRod(vUV.x, .072, fx) * clamp((1.5 - abs(fract((vUV.y - 1.6) / 9. + .5) - .5) * 9.) / max(fy, .0005) + .5, 0., 1.) * clamp(1.5 - fy * .28, 0., 1.));
      }
    } else if (k == 4) {
      highp float fx = fwidth(vUV.x);
      highp float side = min(vUV.x, vAInfo.x - vUV.x);
      a = max(max(aRepeat(p.x, 2., .019, f.x), aRepeat(p.y, 2., .019, f.y)) * .46, aRod(side - .06, .048, fx) * .80);
    } else if (vAInfo.x < .5 || vAInfo.x > 1.5) {
      a = max(aRepeat(p.x, 2., .019, f.x), aRepeat(p.y, 2., .019, f.y)) * .46;
    }
  }
  float fog = (1. - smoothstep(15., 160., z)) / (1. + .009 * z);
  return mix(uABase, uAInk, min(1., a * fog));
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
  frag_decl_ = std::string(o & kOptMediump ? kFragMediump : "") + (vektor() ? kFragDeclVektor : kFragDecl) + (o & kOptMediump ? kFragEndeHighp : "") +
               (o & kOptFrueheTiefe ? kFragOhneDiscard : "");
  return frag_decl_.c_str();
}
const char* AstraWelt::fragment_surface() const { return zaehlen() ? kSurfaceZaehlen : kSurface; }

bool AstraWelt::schattenfeld_aktiv() const { return false; }   // P3.1: kein Schattenfeld (feste Farben, kein Schattenpass)

void AstraWelt::bind(const Program& p) {
  loc_.clear();
  for (const Feld& f : kFelder) {
    const std::string n = std::string("uA") + f.name;
    loc_.push_back({f.name, p.location(n.c_str())});
  }
  l_cam_ = p.location("uACam");
  l_tiefe_ = p.location("uATiefe");
  l_tw_ = p.location("tAWall");
  l_tr_ = p.location("tAKorn");
  l_ts_ = p.location("tASky");
  l_anker_ = p.location("uAAnker");
  l_res_ = p.location("uARes");
}

bool AstraWelt::vektor() const {
  static const bool env = std::getenv("P2_VEKTOR") != nullptr;   // nur für den Shader-Export ohne Profil (malioc)
  return t_ ? vektor_ : (vektor_ || env);
}

bool AstraWelt::profil(const Thema& t) {
  freigeben();
  kopie_ = t;
  t_ = &kopie_;
  vektor_ = t.vektor;
  stufe_ = t.welt_stufe;
  if (t.vektor) return true;   // keine Tabellen
  if (!t.tabelle[0] || !t.tabelle[2]) return fail("Astra-Profil ohne Tabellen");
  tex_[0] = tabelle(*t.tabelle[0], t.fassade_mass[0], t.fassade_mass[1]);
  tex_[2] = tabelle(*t.tabelle[2], t.himmel_mass[0], t.himmel_mass[1]);
  // Korn (P3.1 §5): kleine periodische R8-Textur mit Mips, 64 x 64 über 8 m. Fester Startwert, kein Bildrauschen.
  {
    constexpr int kN = 64;
    std::vector<uint8_t> k(kN * kN);
    uint32_t z = 0x70600u;
    for (int i = 0; i < kN * kN; ++i) {
      z = z * 1664525u + 1013904223u;
      const uint8_t v = static_cast<uint8_t>(z >> 24);
      k[i] = v;
    }
    tex_[1] = gl::createTexture();
    gl::activeTexture(gl::TEXTURE0);
    gl::bindTexture(kTex2D, tex_[1]);
    gl::texImage2D(kTex2D, 0, static_cast<i32>(kR8), kN, kN, kRed, kUByte, k.data(), static_cast<u32>(k.size()));
    gl::texParameteri(kTex2D, kWrapS, static_cast<i32>(kRepeat));
    gl::texParameteri(kTex2D, kWrapT, static_cast<i32>(kRepeat));
    gl::texParameteri(kTex2D, kMag, static_cast<i32>(kLinear));
    gl::texParameteri(kTex2D, kMin, static_cast<i32>(kLinMipLin));
    gl::generateMipmap(kTex2D);
    gl::bindTexture(kTex2D, 0);
  }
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
  c.set_float(l_tiefe_, tiefe_);
  if (l_anker_) c.set_vec4(l_anker_, {anker_[0], anker_[1], anker_[2], anker_[3]});
  if (l_res_) c.set_vec4(l_res_, {res_[0], res_[1], res_[2], res_[3]});
  if (vektor_) return;   // Vektor: keine Tabellen
  c.set_int(l_tw_, kUnitWall);
  c.set_int(l_tr_, kUnitRoad);
  c.set_int(l_ts_, kUnitSky);
  gl::activeTexture(gl::TEXTURE0 + kUnitWall);
  gl::bindTexture(kTex2D, tex_[0]);
  gl::activeTexture(gl::TEXTURE0 + kUnitRoad);
  gl::bindTexture(kTex2D, tex_[1]);
  gl::activeTexture(gl::TEXTURE0 + kUnitSky);
  gl::bindTexture(kTex2D, tex_[2]);
  gl::activeTexture(gl::TEXTURE0);
}

void AstraWelt::material_uniforms(UniformCache&, const Material&, const i32*) {}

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
