#include "p2_daten.h"

#include <sys/stat.h>
#include <zlib.h>

#include <cstdio>
#include <cstring>

namespace p2 {

bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
  const bool gz = in.size() > 2 && in[0] == 0x1f && in[1] == 0x8b;
  if (!gz) { out = in; return true; }
  z_stream s{};
  if (inflateInit2(&s, 16 + MAX_WBITS) != Z_OK) return false;
  out.clear();
  std::vector<uint8_t> buf(1 << 16);
  s.next_in = const_cast<Bytef*>(in.data());
  s.avail_in = static_cast<uInt>(in.size());
  int r = Z_OK;
  while (r == Z_OK) {
    s.next_out = buf.data();
    s.avail_out = static_cast<uInt>(buf.size());
    r = inflate(&s, Z_NO_FLUSH);
    if (r != Z_OK && r != Z_STREAM_END) { inflateEnd(&s); return false; }
    out.insert(out.end(), buf.data(), buf.data() + (buf.size() - s.avail_out));
  }
  inflateEnd(&s);
  return true;
}

bool datei_lesen(const std::string& p, std::vector<uint8_t>& out) {
  FILE* f = std::fopen(p.c_str(), "rb");
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  const long n = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  out.resize(n > 0 ? static_cast<size_t>(n) : 0);
  const bool ok = out.empty() || std::fread(out.data(), 1, out.size(), f) == out.size();
  std::fclose(f);
  return ok;
}

bool datei_schreiben(const std::string& p, const std::vector<uint8_t>& d) {
  const std::string tmp = p + ".tmp";
  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  const bool ok = d.empty() || std::fwrite(d.data(), 1, d.size(), f) == d.size();
  std::fclose(f);
  return ok && std::rename(tmp.c_str(), p.c_str()) == 0;   // atomar: halbe Kacheln gibt es im Cache nie
}

void ordner_anlegen(const std::string& p) {
  for (size_t i = 1; i <= p.size(); ++i)
    if (i == p.size() || p[i] == '/') mkdir(p.substr(0, i).c_str(), 0770);
}

void Kachelcache::init(const std::string& root, Netz* netz) {
  root_ = root;
  netz_ = netz;
  ordner_anlegen(root_ + "/omt");
  std::vector<uint8_t> v;
  if (datei_lesen(root_ + "/omt/vorlage.txt", v)) vorlage_.assign(v.begin(), v.end());
}

// Die Kachel-Vorlage (versionierter Pfad) aus der TileJSON; einmal je Start versucht, sonst die zuletzt bekannte.
bool Kachelcache::vorlage_holen() {
  if (vorlage_versucht_ || !netz_) return !vorlage_.empty();
  vorlage_versucht_ = true;
  std::vector<uint8_t> body;
  uint64_t n = 0;
  if (netz_->get(kTileJson, body, n) != 200) return !vorlage_.empty();
  const std::string j(body.begin(), body.end());
  const size_t t = j.find("\"tiles\"");
  const size_t a = t == std::string::npos ? t : j.find('"', j.find('[', t) + 1);
  const size_t b = a == std::string::npos ? a : j.find('"', a + 1);
  if (b == std::string::npos) return !vorlage_.empty();
  vorlage_ = j.substr(a + 1, b - a - 1);
  datei_schreiben(root_ + "/omt/vorlage.txt", std::vector<uint8_t>(vorlage_.begin(), vorlage_.end()));
  return true;
}

int Kachelcache::saat(const uint8_t* p, size_t n) {
  const uint8_t* e = p + n;
  auto u32 = [&](uint32_t& v) { if (e - p < 4) return false; std::memcpy(&v, p, 4); p += 4; return true; };
  if (n < 16 || std::memcmp(p, "KP2K", 4)) return -1;
  p += 4;
  uint32_t ver, cnt, vl;
  if (!u32(ver) || ver != 1 || !u32(cnt) || !u32(vl) || static_cast<size_t>(e - p) < vl) return -1;
  if (vorlage_.empty()) {
    vorlage_.assign(reinterpret_cast<const char*>(p), vl);
    datei_schreiben(root_ + "/omt/vorlage.txt", std::vector<uint8_t>(p, p + vl));
  }
  p += vl;
  int neu = 0;
  for (uint32_t i = 0; i < cnt; ++i) {
    uint32_t z, x, y, len;
    if (!u32(z) || !u32(x) || !u32(y) || !u32(len) || static_cast<size_t>(e - p) < len) return neu;
    const std::string ziel = pfad(z, x, y);
    std::vector<uint8_t> alt;
    if (!datei_lesen(ziel, alt) || alt.empty()) {
      ordner_anlegen(root_ + "/omt/" + std::to_string(z) + "/" + std::to_string(x));
      if (datei_schreiben(ziel, std::vector<uint8_t>(p, p + len))) ++neu;
    }
    p += len;
  }
  return neu;
}

std::string Kachelcache::pfad(int z, int x, int y) const {
  return root_ + "/omt/" + std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y) + ".mvt";
}

int Kachelcache::lade(int z, int x, int y, std::vector<uint8_t>& mvt) {
  const std::string p = pfad(z, x, y);
  if (datei_lesen(p, mvt) && !mvt.empty()) {
    std::lock_guard<std::mutex> l(mu_);
    stat_.aus_cache++;
    stat_.bytes_cache += mvt.size();
    return 0;
  }
  if (!netz_) { std::lock_guard<std::mutex> l(mu_); stat_.fehlend_offline++; return -1; }
  // C: Zwei Ursprungswelten teilen diesen Cache. Vorlage und .tmp-Datei dürfen nicht
  // gleichzeitig geändert werden. Statistik bleibt über mu_ unabhängig abrufbar.
  std::lock_guard<std::mutex> laden(lade_mu_);
  if (datei_lesen(p, mvt) && !mvt.empty()) {
    std::lock_guard<std::mutex> l(mu_);
    stat_.aus_cache++; stat_.bytes_cache += mvt.size();
    return 0;
  }
  if (!vorlage_holen()) { std::lock_guard<std::mutex> l(mu_); stat_.fehler++; return -2; }
  std::string url = vorlage_;
  auto ersetze = [&](const char* k, int v) { const size_t i = url.find(k); if (i != std::string::npos) url.replace(i, std::strlen(k), std::to_string(v)); };
  ersetze("{z}", z); ersetze("{x}", x); ersetze("{y}", y);
  std::vector<uint8_t> body;
  uint64_t n = 0;
  const int st = netz_->get(url, body, n);
  if (st < 0) { std::lock_guard<std::mutex> l(mu_); stat_.fehlend_offline++; return -1; }
  if (st != 200 && st != 204) { std::lock_guard<std::mutex> l(mu_); stat_.fehler++; return -2; }
  mvt.swap(body);   // 204 / leer: Kachel ohne Inhalt (Meer) - auch das wird gemerkt
  ordner_anlegen(root_ + "/omt/" + std::to_string(z) + "/" + std::to_string(x));
  datei_schreiben(p, mvt.empty() ? std::vector<uint8_t>{0} : mvt);
  std::lock_guard<std::mutex> l(mu_);
  stat_.aus_netz++;
  stat_.bytes_netz += n;
  return 1;
}

}  // namespace p2
