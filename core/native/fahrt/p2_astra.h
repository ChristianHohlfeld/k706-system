// Astras Weltprofil als Kern-ShaderExtension: Kern bleibt unverändert, sein Szenenpass (Sortierung, Tiefe, Draws,
// Zählung) zeichnet; die Extension ersetzt im fragment_surface-Haken die Farbe durch Astras Displayfarbe und beendet
// den Shader dort (keine weitere PBR-Beleuchtung, kein Kern-Nebel, kein Tonemapping, keine Farbkorrektur).
// Lauf 5: Entwurf v5 (astra-cockpit/v5/K706-P32, abgenommen). Zwei Varianten (siehe p2_astra.cpp):
//   Fläche (Violett, Flutlicht) nach P3.1 §5/§6, Vektor (grünes Drahtgitter nur aus Linien) nach P3.2 §3.
// Technische Festlegungen (im Bericht benannt):
//  * uKind kommt je Vertex (aInfo.w) statt je Draw: eine Zelle bleibt ein Draw Call.
//  * Uniform-Namen mit Präfix uA (Kern hat selbst uFogColor).
//  * Nebel-Endzone: zwischen 1+R und R+10 m geht die Farbe in die Himmelsfarbe derselben Blickrichtung über; dahinter
//    verwirft die CPU. Sonst stünden ferne Silhouetten in Nebelfarbe vor dem Himmel und würden aufpoppen.
//  * Nichts im Bild hängt an Tempo, Zeit, Qualitätsstufe oder Lade-Reihenfolge (feste Welt): die Stufen (stufe())
//    gibt es nur noch für die Prüfprogramme und sie ändern das Bild nicht.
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
  const char* name() const override { return vektor() ? "astra-vektor" : "astra-welt"; }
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
  // Variante des Fragmentprogramms: Vektor (Drahtgitter, P3.2 §3) oder Fläche. Gilt ab profil(); muss vor
  // Renderer::init gesetzt sein (das Programm wird dort gebaut).
  void art(bool vektor) { vektor_ = vektor; }
  bool vektor() const;
  // Muster-Anker: Musterkoordinate = lokale Weltposition * (sx, sy) + (ox, oy) [m]. Global verankert (p2_szene), damit
  // Raster und Korn nicht vom Ursprung der lokalen Koordinaten abhängen.
  void anker(float sx, float sy, float ox, float oy) { anker_[0] = sx; anker_[1] = sy; anker_[2] = ox; anker_[3] = oy; }
  // Zielrechteck in Pixeln (für die normierte Bildposition q der Belagsfunktion).
  void ziel(int x, int y, int w, int h) { res_[0] = 1.f / (w > 0 ? w : 1); res_[1] = 1.f / (h > 0 ? h : 1); res_[2] = static_cast<float>(x); res_[3] = static_cast<float>(y); }
  void freigeben();
  void kamera(const kern::Vec3& eye, float tiefe) { cam_ = eye; tiefe_ = tiefe; }   // tiefe: Projektion, m[14]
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
  float tiefe_ = 0;
  float kmh_ = 0;
  int stufe_ = 3;
  bool vektor_ = false;
  float anker_[4] = {1, 1, 0, 0}, res_[4] = {1, 1, 0, 0};
  uint32_t l_anker_ = 0, l_res_ = 0;
  uint32_t gebunden_feld_ = ~0u;
  mutable std::string vert_decl_, frag_decl_;
  struct Loc { const char* name; uint32_t loc; };
  std::vector<Loc> loc_;
  uint32_t l_cam_ = 0, l_tiefe_ = 0, l_speed_ = 0, l_quality_ = 0, l_shadow_uv_ = 0, l_tw_ = 0, l_tr_ = 0, l_ts_ = 0, l_tsun_ = 0;
};

}  // namespace p2
