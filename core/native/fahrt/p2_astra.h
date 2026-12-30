// Astras Weltprofil (astra-look/SPEZ.md, Shader/Welt.vert + Welt.frag) als Kern-ShaderExtension: Kern bleibt
// unverändert, sein Szenenpass (Sortierung, Tiefe, Draws, Zählung) zeichnet; die Extension ersetzt im
// fragment_surface-Haken die Farbe durch Astras Displayfarbe und beendet den Shader dort (SPEZ 1: keine weitere
// PBR-Beleuchtung, kein Kern-Nebel, kein Tonemapping, keine Farbkorrektur).
//
// Abweichungen vom Astra-Referenzprogramm (technisch, im ERGEBNIS-P2 benannt):
//  * uKind kommt je Vertex (aInfo.w) statt je Draw: eine Zelle bleibt ein Draw Call (Wände, Dächer, Straßen, Boden).
//  * Uniform-Namen mit Präfix uA (Kern hat selbst uFogColor).
//  * Nebel-Endzone: zwischen 85 % und 100 % Nebel geht die Farbe in die Himmelsfarbe derselben Blickrichtung über.
//    Sonst stünden ferne Silhouetten in Nebelfarbe vor einem andersfarbigen Himmel und würden beim Nachladen
//    aufpoppen (Auftrag P2, Punkt 1). Unterhalb 85 % gilt Astras Formel unverändert.
//  * Wasserflächen (uKind 5, aInfo.x = 1): mix(uGround, uGlass, 0.7). Astra hat Flächenklassen nicht gestaltet.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "kern/gfx/shader.h"
#include "p2_thema.h"

namespace p2 {

enum AstraArt { kHimmel = 0, kWand = 1, kDach = 2, kStrasse = 3, kGehweg = 4, kBoden = 5, kMarkierung = 6, kKnoten = 7 };

class AstraWelt final : public kern::ShaderExtension {
 public:
  const char* name() const override { return "astra-welt"; }
  kern::Span<const kern::ExtensionAttribute> attributes() const override;
  kern::Span<const char* const> material_keys() const override;
  const char* vertex_declarations() const override;
  const char* vertex() const override;
  const char* fragment_declarations() const override;
  const char* fragment_surface() const override;
  void bind(const kern::Program& program) override;
  void frame_uniforms(kern::UniformCache& cache, const kern::Renderer& renderer) override;
  void material_uniforms(kern::UniformCache& cache, const kern::Material& material, const kern::i32* params) override;

  // Profil setzen (lädt die drei Tabellen auf die GPU; braucht den GL-Kontext). Alte Tabellen werden freigegeben.
  bool profil(const Thema& t);
  void freigeben();
  void kamera(const kern::Vec3& eye) { cam_ = eye; }
  void tempo(float kmh) { kmh_ = kmh; }
  void stufe(int s) { stufe_ = s < 0 ? 0 : s > 3 ? 3 : s; }
  int stufe() const { return stufe_; }
  float tempo_wert() const { const float x = kmh_ < 25.f ? 0.f : kmh_ > 130.f ? 1.f : (kmh_ - 25.f) / 105.f; return x * x * (3 - 2 * x); }
  bool schattenfeld_aktiv() const;   // Stufe 3 und Schattenstärke > 0

  // Schattenfeld (statisches Lichtfeld, SPEZ 2.2) als R8-Textur mit Mips; 0 bei Fehler.
  // mit_mips: r8 enthält alle Stufen hintereinander (groesse^2, (groesse/2)^2, ... 1).
  static uint32_t feld_hochladen(const uint8_t* r8, int groesse, bool mit_mips);
  static void feld_freigeben(uint32_t tex);

 private:
  const Thema* t_ = nullptr;
  Thema kopie_;
  uint32_t tex_[3] = {}, weiss_ = 0;
  kern::Vec3 cam_{0, 0, 0};
  float kmh_ = 0;
  int stufe_ = 3;
  uint32_t gebunden_feld_ = ~0u;
  mutable std::string vert_decl_, frag_decl_;
  struct Loc { const char* name; uint32_t loc; };
  std::vector<Loc> loc_;
  uint32_t l_cam_ = 0, l_speed_ = 0, l_quality_ = 0, l_shadow_uv_ = 0, l_tw_ = 0, l_tr_ = 0, l_ts_ = 0, l_tsun_ = 0;
};

}  // namespace p2
