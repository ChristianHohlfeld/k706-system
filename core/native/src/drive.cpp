#include "drive.h"
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace k706 {

DriveState& drive() { static DriveState d; return d; }

// ------------------------------------------------------------------ Einstellungen
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}
static bool hexOk(const std::string& s, int maxLen) {
    if (s.empty() || (int)s.size() > maxLen) return false;
    for (char ch : s) if (!std::isxdigit((unsigned char)ch)) return false;
    return true;
}

int driveBitParse(const std::string& in) {
    std::string s = trim(in);
    bool inv = false;
    if (!s.empty() && s.back() == '!') { inv = true; s = trim(s.substr(0, s.size() - 1)); }
    size_t c = s.find(':');
    if (c == std::string::npos) return 0;
    std::string fr = trim(s.substr(0, c)), mk = trim(s.substr(c + 1));
    if (!hexOk(fr, 2) || !hexOk(mk, 2)) return 0;
    if (std::strtol(fr.c_str(), nullptr, 16) != 0x24) return 0;   // nur CAN-Box 0x24 Byte 0
    int m = (int)std::strtol(mk.c_str(), nullptr, 16);
    if (m <= 0 || m > 0xFF) return 0;
    return (inv ? 0x100 : 0) | m;
}

bool driveMidsParse(const std::string& in, float out[5]) {
    std::vector<float> v;
    std::string cur;
    auto flush = [&]() -> bool {
        std::string t = trim(cur); cur.clear();
        if (t.empty()) return true;
        for (char ch : t) if (!(std::isdigit((unsigned char)ch) || ch == '.')) return false;
        char* e = nullptr; double x = std::strtod(t.c_str(), &e);
        if (!e || *e) return false;
        v.push_back((float)x);
        return true;
    };
    for (char ch : in) {
        if (ch == ',' || ch == ';' || std::isspace((unsigned char)ch)) { if (!flush()) return false; }
        else cur += ch;
    }
    if (!flush() || v.size() != 5) return false;
    for (int i = 0; i < 5; i++) if (!(v[i] >= 10.f && v[i] <= 300.f)) return false;
    // ±7 % um jede Mitte duerfen sich nicht beruehren: c[i] * 0,93 > c[i+1] * 1,07
    for (int i = 0; i < 4; i++) if (!(v[i] * 0.93f > v[i + 1] * 1.07f)) return false;
    for (int i = 0; i < 5; i++) out[i] = v[i];
    return true;
}

// 2.21.0. Alte Flags auch bei direkter configure()-Uebergabe wirkungslos.
DriveCfg driveCfgParse(const std::string&, const std::string&, const std::string& mids, const std::string&) {
    DriveCfg c;
    c.midsSet = driveMidsParse(mids, c.mid);
    return c;
}

const char* DriveView::glyph() const {
    static const char* const text[] = {"\xe2\x80\x94", "1", "2", "3", "4", "5"};
    if (gearKind == GK_REVERSE && reverse == DS_ON) return "R";
    return text[gearKind == GK_GEAR && stable && !held && gear >= 1 && gear <= 5 ? gear : 0];
}

uint32_t DriveView::key() const {
    const unsigned visible = gearKind == GK_REVERSE ? 6u : gearKind == GK_GEAR ? unsigned(gear) : 0u;
    return 1u | (visible << 4) | (unsigned(hand+1) << 10);
}

static bool validTime(int64_t t) { return t >= 0 && t < INT64_MAX/2; }
static bool near(float a, float b, float frac) { return std::fabs(a-b) <= frac*b; }

void DriveState::dropLock() {
    run.count = run.slot = 0; run.voted = false;
    prev = Pt{}; shift = Shift{};
    candidate = locked = from = 0; shiftAt = 0; stand = false;
}
void DriveState::clearMotion() {
    dropLock();
    orun.count = 0;
    hadVeto=forward=conflict=quarantine=rLike=false;
    vetoBand=0; vetoAt=-1; vetoScale=0;
    rLikeAt=oneAt=axAt=-1; pendingOne=rLikeQ=0; ax=NAN;
}
void DriveState::clearSignals() {
    clearMotion(); breakDir(); oCounted = -1;
    probe.discontinuity();
    rEdge = rAt = hbAt = bAt = canAt = gAt = -1; rRefuted=false;
    reverse = hb = DS_UNK; b24 = -1;
    off = haveSession = false;
}
void DriveState::reset() {
    std::lock_guard<std::mutex> g(mu);
    base=totals(); totAt=-1;   // Summen ueberleben das Ruecksetzen der Prozesszaehler
    counters=GearCounters{}; clearSignals(); probe.reset(); // Lernprofil bleibt fahrzeuggebunden erhalten
}
void DriveState::forgetModel() {
    std::lock_guard<std::mutex> g(mu);
    model = Model{}; replacement = Model{}; lastVote = 0;
    for (Band& b : lad) b = Band{};
    rank = Model{}; profile = PF_OPEN; kScale = 1;
    ++rev; refresh(); clearMotion(); breakDir(); oCounted = -1;
}
void DriveState::configure(const DriveCfg& in) {
    std::lock_guard<std::mutex> g(mu);
    DriveCfg c;
    bool ok = in.midsSet;
    for (int i=0;i<5;++i) {
        ok &= in.mid[i] >= 10 && in.mid[i] <= 300;
        if (i) ok &= in.mid[i-1]*.93f > in.mid[i]*1.07f;
    }
    // Nur kompatible FXQ-Suchprofile akzeptieren. Alte Bit-Flags bleiben aus.
    float lo=100, hi=0;
    for (int i=0;i<5;++i) {
        float ratio=in.mid[i]/GEAR_MID_DEFAULT[i];
        lo=std::min(lo,ratio); hi=std::max(hi,ratio);
    }
    ok &= lo>=.95f && hi<=1.05f && hi<=1.04f*lo;
    bool changed = false;
    for (int i=0;i<5;++i) {
        if (ok) c.mid[i] = in.mid[i];
        changed |= c.mid[i] != cfg.mid[i];
    }
    c.midsSet = ok; c.launchOne = in.launchOne; cfg = c;
    if (changed) {
        model = Model{}; replacement = Model{}; lastVote = 0;
        for (Band& b : lad) b = Band{};
        rank = Model{}; profile = PF_OPEN; kScale = 1;
        ++rev; refresh(); clearMotion(); breakDir(); oCounted = -1;
    }
}

void DriveState::link(int gen, bool connected, bool acc) {
    std::lock_guard<std::mutex> g(mu);
    bool next = connected && acc;
    if (gen != linkGen || up != next) clearSignals();
    linkGen = gen; up = next;
}
void DriveState::onCan(int64_t t) {
    std::lock_guard<std::mutex> g(mu);
    if (!up || !validTime(t)) return;
    if (canAt >= 0 && t < canAt) { clearSignals(); return; }
    if (canAt >= 0 && t-canAt > 5000) {
        // MCU-Ereignisse sind vom CAN-Zeitstempel getrennt.
        clearMotion(); breakDir(); probe.discontinuity(); hbAt=bAt=-1; hb=b24=-1;
    }
    canAt = t;
}
void DriveState::onBody1(int64_t t, bool handbrake) {
    std::lock_guard<std::mutex> g(mu);
    if (!up || off || !validTime(t) || t < hbAt) return;
    hb = handbrake ? DS_ON : DS_OFF; hbAt = t;
    probe.onHand(t,handbrake);
}
void DriveState::onBody24(int64_t t, int byte0) {
    std::lock_guard<std::mutex> g(mu);
    if (!up || off || !validTime(t) || t < bAt) return;
    probe.onBody24(t,byte0);
    b24 = byte0 >= 0 && byte0 <= 255 ? byte0 : -1; bAt = t;
}
void DriveState::onLongitudinal(int64_t t,float ms2) {
    std::lock_guard<std::mutex> g(mu);
    if (!up || off || !validTime(t) || t <= axAt) return;
    axAt=t;
    ax=std::isfinite(ms2) && std::fabs(ms2)<=12.f ? ms2 : NAN;
}
void DriveState::onMcuReverse(int64_t t, int v) {
    std::lock_guard<std::mutex> g(mu);
    if (!up || !validTime(t) || t < rAt) return;
    const int next = v == 0 || v == 1 ? v : DS_UNK;
    probe.onReverse(t,next);
    // Ein unbekannter Poll ist keine Ausschaltflanke. Wiederholungen derselben
    // Meldung dürfen weder die Lernsequenz löschen noch alte Zeitstempel beleben.
    if (next == DS_UNK) return;
    if (next==DS_ON) ++counters.rawOn;
    else ++counters.rawOff;
    if (reverse!=DS_UNK && reverse!=next) ++counters.changes;
    // Eine abgelaufene 1 ohne beobachtete 0 ist keine neue Flanke.
    // In derselben Bewegung auch selten wiederholte Zustände ignorieren.
    if (next==DS_ON && reverse==DS_ON && !freshOn(t)) return;
    if (next==DS_ON && reverse!=DS_ON) {
        const bool movingForward=forward && gAt>=0 && t>=gAt && t-gAt<=250;
        clearMotion(); breakDir();
        conflict=movingForward;
        rRefuted=movingForward;
        rEdge=t;
    }
    if (next==DS_OFF && reverse==DS_ON) {
        if (hadVeto || (!quarantine && freshOn(t))) dropLock();
        hadVeto=false;
        rEdge=-1; conflict=quarantine=rRefuted=false;
        vetoBand=0; vetoAt=-1;
    }
    reverse=next; rAt=t;
}
bool DriveState::freshOn(int64_t t) const {
    return up && reverse==DS_ON && rAt>=0 && t>=rAt && t-rAt<1200;
}
bool DriveState::blocked(int64_t t) const { return freshOn(t) && !quarantine; }
int DriveState::reverseAt(int64_t t) const {
    if (!up || off || rAt < 0 || t < rAt) return DS_UNK;
    // R bleibt wie in 2.20.0 sichtbar, solange die letzte echte MCU-Meldung EIN war: auch bei reinem
    // Aenderungssignal ohne Wiederholung und ueber einen Halt hinweg. Schutz gegen haengendes R: echte
    // AUS-Meldung, Vorwaertsverhaeltnis (Gang 2-5) ab 18 km/h, EIN mitten in bestaetigter Vorwaertsfahrt,
    // isolierte Dauer-1. Grenze: Geht die AUS-Meldung verloren, steht R bis zu einem dieser Ereignisse.
    if (reverse==DS_ON) return rEdge>=0 && !rRefuted && !conflict && !quarantine ? DS_ON : DS_UNK;
    return t-rAt<1200 ? DS_OFF : DS_UNK;
}

// Profilfestigkeit statt Rangsortierung. Nur eine zulässige Position im FXQ-
// Raster, mit einem zum Fahrzeug passenden Skalierungsfaktor.
bool DriveState::profileOK(int slot,float q) const {
    if (slot<1 || slot>5 || slotOf(q)!=slot) return false;
    const float k=q/GEAR_MID_DEFAULT[slot-1];
    if (k<.935f || k>1.065f) return false;
    // R-Bereich mit Sicherheitsabstand, auch bei eigenen Suchmitten.
    if (slot==1 ? q<136.f : q>90.f) return false;
    return true;
}

// Richtungsindiz nur aus frischen, unabhängigen, vorzeichenrichtigen Daten.
// Bei mehr als 1,3 km/h Änderung über jede Hälfte muss auch das Integral
// der Beschleunigung zweimal zum Vorzeichen und Betrag passen.
int DriveState::inertia() const {
    if (run.count<9) return 0;
    int result=0;
    const int start=run.count-9;
    for (int h=0;h<2;++h) {
        const int a=start+4*h;
        float dv=run.p[a+4].v-run.p[a].v;
        if (std::fabs(dv)<1.30f) return 0;
        float integral=0;
        for (int j=a+1;j<=a+4;++j) {
            const Pt& p=run.p[j];
            if (!std::isfinite(p.ax) || p.t-run.p[j-1].t>160) return 0;
            integral+=.0036f*p.ax*float(p.t-run.p[j-1].t);
        }
        const float k=integral/dv;
        if (std::fabs(k)<.65f || std::fabs(k)>1.35f) return 0;
        const int sign=k>0 ? 1 : -1;
        if (result && result!=sign) return 0;
        result=sign;
    }
    return result;
}

// Breite Suchfenster sind KEINE Anzeigegrenzen. Kein Raten bei Doppeltreffer.
int DriveState::slotOf(float q) const {
    int selected = 0;
    for (int i=0;i<5;++i) if (near(q,cfg.mid[i],.09f)) {
        if (selected) return 0;
        selected = i+1;
    }
    return selected;
}
void DriveState::refresh() {
    learned = 0;
    float lo = 1000, hi = 0;
    for (int i=0;i<5;++i) {
        const auto& b = model.b[i];
        if (b.votes < 2) continue;
        ++learned;
        float scale = b.q/cfg.mid[i];
        lo = std::min(lo,scale); hi = std::max(hi,scale);
    }
    ready = learned == 5 && hi <= 1.05f*lo;
    for (int i=1;i<5;++i) ready &= model.b[i-1].q > model.b[i].q*1.12f;
}
void DriveState::vote(int slot, float q) {
    if (profile==PF_NO || !profileOK(slot,q)) return;
    const int i = slot-1;
    Bin& b = model.b[i];
    Bin& alt = replacement.b[i];
    if (lastVote == slot) {
        if (b.votes == 2 && alt.votes && near(q,b.q,.022f)) { alt = Bin{}; ++rev; }
        return;
    }
    lastVote = slot;
    if (b.votes == 0) {
        b = {q,1};
    } else if (near(q,b.q,b.votes == 1 ? .030f : .022f)) {
        if (b.votes == 2 && !alt.votes) return; // Normalfall: keine Drift, kein Write
        if (b.votes == 1) b = {(b.q+q)*.5f,2};
        alt = Bin{};
    } else if (b.votes == 1) {
        b = {q,1}; // Einzelprobe nie als Anker behandeln
    } else {
        if (!alt.votes || !near(q,alt.q,.018f)) alt = {q,1};
        else if (alt.votes < 2) alt = {(alt.q+q)*.5f,2};
        else return;
        if (alt.votes == 2) {
            // Nachweis einer gemeinsamen Skalenaenderung an zwei Baendern.
            bool common = false;
            const float scale = alt.q/b.q;
            for (int j=0;j<5;++j) if (j != i && replacement.b[j].votes == 2) {
                const float other = replacement.b[j].q/model.b[j].q;
                common |= (scale-1)*(other-1)>0 && near(scale,other,.018f);
            }
            if (common) {
                model = Model{}; replacement = Model{}; lastVote = 0;
                shift = Shift{}; locked = from = 0; shiftAt = 0;
            } else if (!ready) {
                b = alt; alt = Bin{}; // widerspruechliches Teilprofil reparieren
            }
        }
    }
    ++rev; refresh();
}

// Frueheste Freigabe mit sechs frischen Paaren. Die Bewegungsprobe verhindert,
// dass eine zufaellig passende konstante Leerlauf- oder Zwischengasdrehzahl reicht.
void DriveState::sample(Pt x) {
    const bool rankMode = profile==PF_NO;
    const int slot = rankMode ? rankSlot(x.q) : profSlot(x.q);
    // Ein tatsächliches R-nahes Plateau sperrt auch ein anschließendes
    // kurzes Ausrollen mit freier, zufällig passender Motordrehzahl.
    // R3: Die Zone gehoert zum FXQ-Profil. Nach Widerlegung kann dort der 1. Gang liegen.
    if (!rankMode && x.q>=104.f && x.q<=135.f) {
        if (rLikeAt<0 || !near(x.q,rLikeQ,.035f)) { rLikeAt=x.t; rLikeQ=x.q; }
        if (x.t-rLikeAt>=400) {
            rLike=true; forward=false; oneAt=-1; shift=Shift{};
            quarantine=false; vetoBand=0;
        }
    } else rLikeAt=-1;
    if (blocked(x.t) && slot>=2 && x.v>=18.f) conflict=true;
    if (reverse==DS_ON && rEdge>=0 && slot>=2 && x.v>=18.f) rRefuted=true;
    const bool jump = prev.t >= 0 && !near(x.q,prev.q,.020f);
    // Median der sieben vorherigen Innovationsbetraege, ohne aktuelle Probe.
    float limit = std::max(21.f,.008f*prev.n);
    if (locked && run.count>=8) {
        float e[7];
        for (int j=0;j<7;++j) {
            const Pt& a=run.p[run.count-8+j];
            const Pt& b=run.p[run.count-7+j];
            e[j]=std::fabs(b.n-a.n-a.q*(b.v-a.v));
        }
        // Feste kleine Folge, keine Heap-Allokation.
        for (int j=1;j<7;++j)
            for (int k=j;k>0 && e[k-1]>e[k];--k) std::swap(e[k-1],e[k]);
        limit=std::max(limit,std::min(58.f,3.3f*e[3]));
    }
    const float residual = std::fabs(x.n-prev.n-prev.q*(x.v-prev.v));
    if (locked && (slot != locked || jump || residual > limit || !near(x.q,cur().b[locked-1].q,.027f))) {
        shift = {prev,locked,false};
        locked = from = 0; shiftAt = 0;
        run.count = 0;
    }
    if (shift.from) {
        if (x.t-shift.p.t > 3000) shift = Shift{};
        else {
            const float error = x.n-shift.p.n-shift.p.q*(x.v-shift.p.v);
            shift.separated |= std::fabs(error) >= std::max(120.f,.075f*shift.p.n)
                && std::fabs(x.v-shift.p.v) <= std::max(3.f,.12f*shift.p.v);
        }
    }
    prev = x;
    candidate = slot;
    if (!slot) { run.count = 0; return; }
    if (slot != run.slot || jump) run.count = 0;
    int cut = 0;
    while (cut < run.count && (x.t-run.p[cut].t > 1800 || run.count-cut >= 24)) ++cut;
    if (cut) {
        for (int i=cut;i<run.count;++i) run.p[i-cut]=run.p[i];
        run.count -= cut;
    }
    float low=x.q, high=x.q;
    for (int i=0;i<run.count;++i) {
        low = std::min(low,run.p[i].q); high = std::max(high,run.p[i].q);
    }
    if (high > 1.03f*low) {
        run.count = 0;
        if (locked) { shift = {run.p[0],locked,false}; locked = from = 0; shiftAt = 0; }
    }
    if (!run.count) {
        run.slot=slot; run.voted=false;
        runT0=x.t; runLo=runHi=x.q; runN=x.n; runV=x.v; runLaunch=false;
    } else {
        runLo=std::min(runLo,x.q); runHi=std::max(runHi,x.q);
        runN=std::min(runN,x.n); runV=std::min(runV,x.v);
    }
    run.p[run.count++] = x;
    const int64_t duration = x.t-run.p[0].t;
    if (run.count < 6 || duration < 500) return;

    Pt a=x,b=x;
    float sum=0;
    for (int i=0;i<run.count;++i) {
        const Pt& p = run.p[i];
        if (p.v < a.v) a=p;
        if (p.v > b.v) b=p;
        sum += p.q;
    }
    const float q = sum/run.count;
    const float dv=b.v-a.v, dn=b.n-a.n;
    const bool follows = dn >= 25.f && std::fabs(dn-q*dv) <= std::max(20.f,.35f*q*dv);
    const int i=slot-1;
    const bool evidence=follows && run.count>=9 && duration>=800 &&
        dv>=std::max(1.35f,.018f*b.v) && dn>=45.f && (rankMode ? rankSlot(q) : profSlot(q))==slot;
    const int sign=inertia();
    if (sign) ++counters.axWindows;
    if (sign<0) { clearMotion(); breakDir(); rLike=true; return; }
    if (sign>0 && !blocked(x.t)) { forward=true; rLike=false; }

    // Frisches R hat Vorrang. Defektfall: kontinuierliche 1 auch jenseits
    // einer eindeutigen Folge zweier verschiedener hoher Vorwärtsverhältnisse.
    // Bis zur zweiten Bestätigung wird keinerlei Ziffer gelernt/angezeigt.
    if (blocked(x.t)) {
        if (evidence && slot>=2 && x.v>=25.f && !rLike) {
            const float scale=q/GEAR_MID_DEFAULT[i];
            if (!vetoBand || x.t-vetoAt>20000 || !near(scale,vetoScale,.04f)) {
                vetoBand=slot; vetoAt=x.t; vetoScale=scale;
            } else if (vetoBand!=slot && x.v>=38.f && x.t-rEdge>=5000 &&
                       x.t-vetoAt>=1000 && slot>=3) {
                quarantine=true; conflict=true; rRefuted=true; ++counters.isolated;
                dropLock(); return; // nächste Qualifikation beginnt von null
            }
        }
        return;
    }
    // Erstes Band nach Start/Lücke nur mit ansteigendem Tempo. Über
    // 65 km/h liegt R im Kraftschluss bereits außerhalb des Drehzahlfensters.
    const bool opens = slot>=2 && x.v>=18.f &&
        (forward || x.v>=65.f || (b.t>a.t && dv>=1.35f && x.v-run.p[0].v>=1.15f));
    if (rLike && !forward) {
        if (evidence && slot>=3 && x.v>=38.f && b.t>a.t && dv>=2.f) rLike=false;
        else return;
    }
    // R3 Dauerband: Bei entschiedenem Profil genuegt ein langer ruhiger Abschnitt genau im Band (Autobahn,
    // Neustart in Gleichfahrt). Dies ist ein Gleichlauf-Indiz, kein Kraftschlussbeweis: Ein frei drehender
    // Motor kann bei konstantem Tempo dieselben Werte liefern (siehe release_acceptance.cpp).
    const Bin& sb=cur().b[i];
    const float center = sb.votes ? sb.q : cfg.mid[i]*kScale;
    const bool steady = profile!=PF_OPEN && slot>=2 && !locked && runT0>=0 && x.t-runT0>=5000 &&
        runN>=1500.f && runV>=30.f && (sb.votes || profile==PF_OK) &&
        runLo>=.977f*center && runHi<=1.023f*center;
    if (slot==1 && !forward) {
        // Keine dauerhafte Stimme ohne Richtung. Erst ein plausibler
        // Anschluss an 2/3 bei ununterbrochener Fahrt bestätigt diesen Besuch.
        if (evidence) { pendingOne=q; oneAt=x.t; }
        // R3, im Release AUS (cfg.launchOne): 1 schon aus dem Anfahren, bei bestaetigtem Profil (R liegt dann
        // 15,6 % daneben), wenn an genau dieser Stelle schon ein Vorwaertsgang bewiesen wurde (Wechsel 1 -> 2
        // ohne Halt), ohne R-Plateau und bei ruhendem Verhaeltnis. Grenze: Rueckwaerts mit genau 15,6 %
        // proportional schleifender Kupplung ueber 10 km/h liefert dieselben Messwerte. Deshalb bleibt die 1
        // beim Anfahren ein Strich, bis das Radio eine Richtungsquelle belegt; 2 -> 1 im Rollen zeigt die 1.
        bool launch=false;
        if (cfg.launchOne && evidence && profile==PF_OK && !rLike && fwdNear(q)) {
            const int third=run.count/3;
            float head=0, tail=0;
            for (int j=0;j<third;++j) { head+=run.p[j].q; tail+=run.p[run.count-1-j].q; }
            launch = std::fabs(head-tail) <= .015f*tail;
        }
        if (!launch) return;
        if (!runLaunch) { runLaunch=true; ++counters.launchOne; }
    }
    if (slot>=2 && !forward && !opens && !steady) return;
    if (!run.voted && (evidence || (steady && !sb.votes))) {
        if (slot>=2 && slot<=3 && oneAt>=0 && x.t-oneAt<=3000 &&
            near(pendingOne/GEAR_MID_DEFAULT[0],q/GEAR_MID_DEFAULT[i],.045f))
            vote(1,pendingOne);
        oneAt=-1;
        vote(slot,q); run.voted=true;
    }
    // Keine globale Sperre. Nur das tatsächlich befahrene Band zählt.
    const auto& bin=cur().b[i];
    if (!bin.votes || (!rankMode && replacement.b[i].votes) || (bin.votes==1 && !run.voted && !steady && !locked)) {
        locked=from=0; shiftAt=0; return;
    }
    // Ein intern passendes Einzelband ist vor der Profilentscheidung noch keine sichtbare Zahl.
    // Es darf deshalb auch keine Quelle eines spaeteren Schaltimpulses sein.
    if (profile==PF_OPEN || locked) return;
    // Nur der zusammenhaengende passende Schluss zaehlt. Fruehe Proben
    // waehrend des Einkuppelns blockieren nicht das ganze 1,8-s-Lernfenster.
    Pt lower=x,upper=x;
    bool pass=steady;
    for (int j=run.count-1;j>=0 && !pass;--j) {
        const Pt& p=run.p[j];
        if (!near(p.q,bin.q,.023f)) break;
        if (p.v < lower.v) lower=p;
        if (p.v > upper.v) upper=p;
        if (run.count-j<6 || x.t-p.t<500) continue;
        const float span=upper.v-lower.v, rise=upper.n-lower.n, expected=bin.q*span;
        if (span>=std::max(.60f,.009f*upper.v) && rise>=25.f &&
            std::fabs(rise-expected)<=std::max(20.f,.35f*expected)) { pass=true; break; }
    }
    if (!pass) return;
    if (steady) ++counters.steady;
    locked = slot; forward=true;
    if (shift.from && shift.from != locked && shift.separated) {
        from = shift.from; shiftAt = x.t;
    }
    shift = Shift{};
}

void DriveState::onG2(int64_t t, float rpm, float kmh, int s, bool kOff, int64_t standSince) {
    std::lock_guard<std::mutex> g(mu);
    if (!up) return;
    if (!validTime(t) || (gAt>=0 && t<gAt)) { clearSignals(); return; }
    if ((haveSession && s != session) || kOff != off) {
        clearMotion(); breakDir(); oCounted=-1; probe.discontinuity(); hbAt=bAt=gAt=-1; hb=b24=-1;
        // Neuer Kombi-Zustand bleibt getrennt von der MCU-Linkgeneration.
        if (kOff) { rAt=rEdge=-1; reverse=DS_UNK; rRefuted=false; }
    }
    off = kOff; session = s; haveSession = true;
    if (off || gAt == t) return;
    ++counters.g2;
    // Auch lange Gleichfahrt muss Summen sichern koennen; nur Revision markieren, nie hier schreiben.
    if (totAt<0) totAt=t;
    else if (t-totAt>=300000) { totAt=t; ++rev; }
    // R3: Der Abfragetakt ist 100-150 ms und adaptiv (Car.java). Ein einzelner verlorener Rahmen darf die
    // Bewegung nicht verwerfen: zaehlen ab 250 ms, verwerfen erst ab GAP_MS.
    if (gAt >= 0 && t-gAt > 250) ++counters.gaps;
    if (gAt >= 0 && t-gAt > GAP_MS) { ++counters.longGaps; clearMotion(); breakDir(); }
    gAt = t;
    const bool validSpeed = std::isfinite(kmh) && kmh>=0 && kmh<=250 &&
        (prev.t<0 || std::fabs(kmh-prev.v) <= .6f + .045f*float(t-prev.t));
    probe.onG2(t,validSpeed ? kmh : NAN);
    if (!validSpeed || !std::isfinite(rpm) || rpm<0 || rpm>7200) {
        clearMotion(); breakDir(); return;
    }
    if (kmh<3 || standSince>0) {
        // Ein widerlegtes altes EIN wird im Halt vergessen, damit das naechste EIN wieder als Flanke zaehlt.
        // Ein unwiderlegtes EIN bleibt: Rangieren mit Halt zeigt weiter R.
        if (!stand && reverse==DS_ON && !freshOn(t) && rRefuted) {
            reverse=DS_UNK; rAt=rEdge=-1; rRefuted=false;
        }
        clearMotion(); breakDir(); oCounted=-1; stand = true; lastVote = 0; return;
    }
    stand = false;
    // Die Fahrtrichtung kann nur ueber den Stand wechseln. Unter 6 km/h endet die Richtungsphase.
    if (kmh<6) breakDir();
    if (kmh<10) { clearMotion(); return; }
    if (rpm<1100) {
        dropLock(); oneAt=rLikeAt=-1; forward=false; quarantine=false; vetoBand=0;
        orun.count=0;
        return;
    }
    if (hadVeto && !blocked(t)) {
        // Fristablauf/defekter Eingang: kein Sample unter Veto weiterverwenden.
        dropLock(); vetoBand=0; vetoAt=-1;
    }
    hadVeto=blocked(t);
    ++counters.eligible;
    if (hadVeto) ++counters.veto;
    const float signedA=axAt>=0 && axAt<=t && t-axAt<=80 && axAt>prev.t ? ax : NAN;
    const Pt pt{t,kmh,rpm,rpm/kmh,signedA};
    sample(pt);
    if (hadVeto) orun.count=0;
    else observe(pt);
    if (rLike) ++counters.rBand;
    if (!forward && candidate==1) ++counters.oneDeferred;
    if (locked && forward && !blocked(t) && profile!=PF_OPEN) {
        ++counters.shown[locked-1];
        if (profile==PF_NO) ++counters.rankShown;
        if (reverseAt(t)==DS_UNK) ++counters.unknownRDigits;
    } else ++counters.dash;
}
DriveView DriveState::view(int64_t now, int64_t* nextMs) {
    std::lock_guard<std::mutex> g(mu);
    DriveView v;
    int64_t next = INT64_MAX;
    v.learned = learned; v.ready = ready;
    v.profile = profile; v.bands = fwdBands();
    if (up && !off && validTime(now)) {
        v.reverse = reverseAt(now);
        v.forwardContext=forward && gAt>=0 && now>=gAt && now-gAt<=250;
        v.rConflict=conflict && freshOn(now);
        v.rQuarantine=quarantine && freshOn(now);
        if (bAt>=0 && now>=bAt && now-bAt<10000) v.body24=b24;
        if (v.reverse == DS_ON) { v.gearKind = GK_REVERSE; v.revSrc = RS_MCU28; }
        else if (gAt>=0 && now>=gAt && now-gAt<=GAP_MS) {
            v.ratio = prev.t<0 ? NAN : prev.q;
            v.candidate = candidate;
            if (stand) v.gearKind = GK_STAND;
            else if (!blocked(now) && locked && forward && profile!=PF_OPEN) {
                v.lockedVotes=cur().b[locked-1].votes;
                v.gearKind = GK_GEAR; v.gear=locked;
                v.stable = v.inferred = true;
                v.gearAt = shiftAt; v.shiftFrom=from;
                next = gAt+GAP_MS+1-now;
            }
        }
        if (hbAt>=0 && now>=hbAt && now-hbAt<=10000) {
            v.hand=hb; next=std::min(next,hbAt+10001-now);
        }
    }
    if (nextMs) *nextMs=next;
    return v;
}

std::string DriveState::describe(int64_t now) {
    const auto v = view(now);
    char b[256];
    std::snprintf(b,sizeof b,"modell=%d/5 voll=%d gang=%s berechnet=%d kandidat=%d q=%.2f von=%d r=%d hand=%d b24=%d vor=%d konflikt=%d isoliert=%d stimmen=%d",
        v.learned,int(v.ready),v.glyph(),int(v.inferred),v.candidate,
        std::isfinite(v.ratio)?v.ratio:-1.f,v.shiftFrom,v.reverse,v.hand,v.body24,
        int(v.forwardContext),int(v.rConflict),int(v.rQuarantine),v.lockedVotes);
    const auto count=gearCounters();
    const auto sum=gearTotals();
    static const char* const state[]={"offen","bestaetigt","widerlegt"};
    uint64_t digits=0;
    for (uint64_t n:sum.shown) digits+=n;
    // Summen ueber alle Fahrten: Proben mit Zahl / ohne Zahl, Profilurteile, Luecken. Keine Rohfahrten.
    return std::string(b)+" profil="+state[v.profile]+" baender="+std::to_string(v.bands)
        +" g2="+std::to_string(count.g2)+" mcuOn="+std::to_string(count.rawOn)
        +" mcuOff="+std::to_string(count.rawOff)+" luecken="+std::to_string(count.gaps)
        +" | summe g2="+std::to_string(sum.g2)+" auswertbar="+std::to_string(sum.eligible)
        +" zahl="+std::to_string(digits)+" (1:"+std::to_string(sum.shown[0])+" 2:"+std::to_string(sum.shown[1])
        +" 3:"+std::to_string(sum.shown[2])+" 4:"+std::to_string(sum.shown[3])+" 5:"+std::to_string(sum.shown[4])
        +") strich="+std::to_string(sum.dash)+" rang="+std::to_string(sum.rankShown)
        +" bestaetigt="+std::to_string(sum.confirmed)+" widerlegt="+std::to_string(sum.refuted)
        +" luecken250="+std::to_string(sum.gaps)+" luecken700="+std::to_string(sum.longGaps)
        +" dauerband="+std::to_string(sum.steady)+" anfahr1="+std::to_string(sum.launchOne);
}

// ------------------------------------------------------------------ R3: Struktur statt Profilglaube
// Das Modell prueft die beobachtete Struktur. Es beweist weder Kraftschluss noch die mechanische Nummer:
// gleiche Teilmengen verschiedener Getriebe bleiben ununterscheidbar (release_acceptance.cpp).
// Jedes dynamisch qualifizierte Band kommt in eine kleine Leiter (Verhaeltnis, Besuche, vorwaerts-bewiesen,
// direkte Schaltverbindungen). Das FXQ-Profil gilt erst, wenn mindestens zwei Vorwaertsbaender – eines davon auf
// Platz 1 oder 2 – mit gemeinsamem Massstab auf Profilplaetzen liegen und KEIN Vorwaertsband daneben liegt.
// Liegt eines daneben, ist das Profil widerlegt: Profilzahlen sofort weg, Nummern nur noch aus der Leiter.
GearCounters DriveState::totals() const {
    GearCounters s=base;
    const GearCounters& c=counters;
    s.g2+=c.g2; s.gaps+=c.gaps; s.eligible+=c.eligible; s.dash+=c.dash;
    for (int i=0;i<5;++i) s.shown[i]+=c.shown[i];
    s.confirmed+=c.confirmed; s.refuted+=c.refuted; s.longGaps+=c.longGaps;
    s.steady+=c.steady; s.launchOne+=c.launchOne; s.rankShown+=c.rankShown;
    return s;
}
int DriveState::profSlot(float q) const {
    const int slot=slotOf(q);
    return profileOK(slot,q) ? slot : 0;
}
int DriveState::rankSlot(float q) const {
    int selected=0;
    for (int i=0;i<5;++i) if (rank.b[i].votes && near(q,rank.b[i].q,.04f)) {
        if (selected) return 0;
        selected=i+1;
    }
    return selected;
}
bool DriveState::fwdNear(float q) const {
    for (const Band& b:lad) if (b.visits && b.fwd && near(q,b.q,.04f)) return true;
    return false;
}
int DriveState::fwdBands() const {
    int n=0;
    for (const Band& b:lad) n+=b.visits && b.fwd;
    return n;
}
// Ende einer Richtungsphase (Stand, < 6 km/h, lange Luecke, ungueltige Daten, neuer Link, R-Flanke).
void DriveState::breakDir() { oPrev=-1; oEnd=-1; orun.count=0; }
void DriveState::removeBand(int i) {
    lad[i]=Band{};
    for (Band& b:lad) b.link&=~(1u<<i);
    if (oPrev==i) oPrev=-1;
    if (oCounted==i) oCounted=-1;
}

// Profilunabhaengiger Beobachter: derselbe Nachweis wie fuer die erste Freigabe (>= 9 Paare ueber >= 800 ms,
// Verhaeltnis innerhalb 3 %, Drehzahl folgt dem Tempo), aber fuer JEDES Verhaeltnis.
void DriveState::observe(const Pt& x) {
    if (orun.count && !near(x.q,orun.p[orun.count-1].q,.020f)) orun.count=0;
    int cut=0;
    while (cut<orun.count && (x.t-orun.p[cut].t>1800 || orun.count-cut>=24)) ++cut;
    if (cut) {
        for (int i=cut;i<orun.count;++i) orun.p[i-cut]=orun.p[i];
        orun.count-=cut;
    }
    float low=x.q, high=x.q;
    for (int i=0;i<orun.count;++i) { low=std::min(low,orun.p[i].q); high=std::max(high,orun.p[i].q); }
    if (high>1.03f*low) orun.count=0;
    if (!orun.count) orun.voted=false;
    orun.p[orun.count++]=x;
    if (orun.voted) { if (oPrev>=0) oEnd=x.t; return; }
    if (orun.count<9 || x.t-orun.p[0].t<800) return;
    Pt a=x,b=x;
    float sum=0;
    for (int i=0;i<orun.count;++i) {
        const Pt& p=orun.p[i];
        if (p.v<a.v) a=p;
        if (p.v>b.v) b=p;
        sum+=p.q;
    }
    const float q=sum/orun.count, dv=b.v-a.v, dn=b.n-a.n;
    if (!(dn>=45.f && dv>=std::max(1.35f,.018f*b.v) && std::fabs(dn-q*dv)<=std::max(20.f,.35f*q*dv))) return;
    orun.voted=true;
    visit(q,x,b.t>a.t && x.v-orun.p[0].v>=1.15f);
}

void DriveState::visit(float q, const Pt& x, bool rising) {
    if (!(q>=15.f && q<=200.f)) return;
    int i=-1;
    float best=.05f;   // dasselbe Band (Messversatz beim Beschleunigen/Verzoegern eingeschlossen)
    for (int j=0;j<NB;++j) if (lad[j].visits) {
        const float d=std::fabs(q-lad[j].q)/lad[j].q;
        if (d<=best) { best=d; i=j; }
    }
    bool changed=false;
    // Ein ununterbrochener Besuch zaehlt einmal; Stand oder ein anderes Band erlauben den naechsten.
    const bool counts = i<0 || i!=oCounted;
    if (i<0) {
        for (int j=0;j<NB && i<0;++j) if (!lad[j].visits) i=j;
        for (int j=0;j<NB && i<0;++j) if (lad[j].visits==1 && !lad[j].fwd) i=j;
        for (int j=0;j<NB && i<0;++j) if (lad[j].visits==1) i=j;
        if (i<0) return;   // voll mit mehrfach belegten Baendern: nichts verdraengen
        removeBand(i);
        lad[i].q=lad[i].saved=q; lad[i].visits=1; changed=true;
    } else if (counts) {
        Band& b=lad[i];
        if (b.visits==1) b.q=(b.q+q)*.5f;
        else b.q+=.25f*(q-b.q);
        if (b.visits<3) { ++b.visits; changed=true; }
        if (std::fabs(b.q-b.saved)>.005f*b.saved) { b.saved=b.q; changed=true; }
    }
    if (counts) {
        lad[i].age=0;
        for (int j=0;j<NB;++j) if (j!=i && lad[j].visits) {
            Band& o=lad[j];
            const float r=o.q>lad[i].q ? o.q/lad[i].q : lad[i].q/o.q;
            // Heuristik: bei weniger als 9 % Abstand das aeltere Band abbauen (kein allgemeines Getriebegesetz).
            if (r<1.09f) { if (--o.visits==0) removeBand(j); changed=true; }
            // Ein Einzelbesuch ohne Wiederkehr (Schleifplateau) verfaellt nach sechs anderen Besuchen.
            else if (o.visits==1 && ++o.age>=6) { removeBand(j); changed=true; }
        }
        oCounted=i;
    }
    Band& b=lad[i];
    // Vorwaertsindiz im angenommenen Getriebebereich: q<=92 mit Tempoanstieg oder >=65 km/h.
    // Hoehere Baender brauchen ein verbundenes zweites Band. Freier Motorlauf/Schlupf oder eine
    // abweichende R-Uebersetzung koennen dieselben Daten liefern; dies ist kein Richtungsbeweis.
    bool fwd=b.fwd;
    if (q<=92.f && (rising || x.v>=65.f)) fwd=true;
    if (oPrev>=0 && oPrev!=i && lad[oPrev].visits) {
        Band& p=lad[oPrev];
        if (std::min(p.q,b.q)<=92.f) {
            if (!p.fwd) { p.fwd=true; changed=true; }
            fwd=true;
        }
        if (oEnd>=0 && orun.p[0].t-oEnd<=6000 && !(b.link>>oPrev&1u)) {
            b.link|=1u<<oPrev; p.link|=1u<<i; changed=true;
        }
    }
    if (fwd!=b.fwd) { b.fwd=fwd; changed=true; }
    oPrev=i; oEnd=x.t;
    if (changed) { ++rev; judge(); }
}

void DriveState::judge(bool quiet) {
    unsigned mask=0;
    float scale[6]={0};
    bool contra=false;
    for (const Band& b:lad) if (b.visits && b.fwd) {
        const int slot=profSlot(b.q);
        if (slot) { mask|=1u<<slot; scale[slot]=b.q/cfg.mid[slot-1]; }
        // Vorwaertsband neben allen Profilplaetzen. Zwischen 130 und 136 sowie ueber 154 (schleifende
        // Kupplung, Messversatz beim Anfahren) wird nichts geurteilt.
        else if (b.q<=92.f || (b.q>=96.f && b.q<130.f)) contra=true;
    }
    float sum=0;
    int n=0;
    for (int i=1;i<=5;++i) if (mask>>i&1u) {
        sum+=scale[i]; ++n;
        // Gemeinsamer Massstab. Untere Gaenge duerfen unter Beschleunigung etwas hoeher lesen (Tempo und
        // Drehzahl eines Rahmens sind nicht gleich alt); im 1. Gang bei kleinem Tempo am meisten.
        for (int j=i+1;j<=5;++j) if (mask>>j&1u) {
            const float r=scale[i]/scale[j];
            if (r<.975f || r>(i==1 ? 1.08f : 1.045f)) contra=true;
        }
    }
    // Modellkonsistent: zwei Plaetze mit einem niedrigen Profilplatz, oder drei mit gemeinsamer Skala.
    // Die absoluten q-Zonen identifizieren einen Gang NICHT unabhaengig vom Getriebe.
    // Ein einmal widerlegtes Profil darf durch Altern einzelner Baender nicht wieder gueltig werden.
    const int next = (contra || profile==PF_NO) ? PF_NO : ((n>=2 && (mask&6u)) || n>=3) ? PF_OK : PF_OPEN;
    if (next==PF_OK) kScale=sum/float(n);
    if (next!=profile) {
        if (!quiet && next==PF_OK) ++counters.confirmed;
        if (!quiet && next==PF_NO) ++counters.refuted;
        // Eine Profilzahl ueberlebt die Widerlegung nicht; eine Rangzahl nicht den Moduswechsel.
        if (next!=PF_OK || profile==PF_NO) {
            locked=from=0; shiftAt=0; shift=Shift{}; run.count=0;
            rLike=false; rLikeAt=-1;
        }
        profile=next; ++rev;
    }
    if (profile==PF_NO) renumber();
}

// Heuristische Rangfolge unter angenommenen q-Zonen: 1 >=96, 2 in 63..92 oder Anschluss an 1.
// Weitere Nummern folgen beobachteten Verbindungen und typischen Stufenspruengen, je Band zwei Besuche.
// Das schliesst ausgelassene Gaenge NICHT aus: release_acceptance.cpp zeigt den falschen Anschluss.
void DriveState::renumber() {
    int idx[NB], n=0;
    for (int j=0;j<NB;++j) if (lad[j].visits>=2 && lad[j].fwd) {
        int k=n++;
        for (;k>0 && lad[idx[k-1]].q<lad[j].q;--k) idx[k]=idx[k-1];
        idx[k]=j;
    }
    Model next;
    int k=0;
    while (k<n && lad[idx[k]].q>=96.f) ++k;
    int last=-1;
    if (k==1) { next.b[0]={lad[idx[0]].q,2}; last=idx[0]; }
    int label=0;
    if (k<n) {
        const Band& b=lad[idx[k]];
        bool two=b.q>=63.f && b.q<=92.f;
        if (!two && last>=0) {
            const float r=lad[last].q/b.q;
            two=r>=1.5f && r<=2.15f && (b.link>>last&1u);
        }
        if (two) { next.b[1]={b.q,2}; label=2; last=idx[k]; ++k; }
    }
    // Angenommene Einzelspruenge: 2->3 bis 1,70, 3->4 bis 1,48, darueber bis 1,40.
    // Enge Doppelspruenge koennen trotzdem hineinpassen; keine allgemeine Vollstaendigkeitsgarantie.
    static const float top[]={0,0,1.70f,1.48f,1.40f};
    if (label==2) for (;k<n && label<5;++k) {
        const Band& b=lad[idx[k]];
        const float r=lad[last].q/b.q;
        if (r<1.12f || r>top[label] || !(b.link>>last&1u)) break;
        next.b[label++]={b.q,2}; last=idx[k];
    }
    bool same=true;
    for (int i=0;i<5;++i)
        same&=next.b[i].votes==rank.b[i].votes && std::fabs(next.b[i].q-rank.b[i].q)<=.005f*rank.b[i].q;
    if (same) return;
    // Umnummerierung: keine alte Zahl stehen lassen.
    bool renamed=false;
    for (int i=0;i<5;++i) renamed|=next.b[i].votes!=rank.b[i].votes || !near(next.b[i].q,rank.b[i].q,.04f);
    rank=next;
    if (renamed) { locked=from=0; shiftAt=0; shift=Shift{}; run.count=0; }
}

// Format 2213: 5 Suchmitten, 2 x 5 Profilplaetze, Leiter (8 Baender), 16 Summenzaehler, 8 Hexstellen
// gegen versehentliche Beschaedigung. Keine ABI-abhaengigen Struct-Dumps, keine Fahrdaten, Orte oder
// Zeitstempel. Die Widerlegung bleibt im letzten Feld (0/1) gespeichert; eine Bestaetigung wird beim
// Laden aus der Leiter neu gebildet. Nur forgetModel/Profilwechsel darf die Widerlegung aufheben.
static uint32_t integrity(const std::string& s) {
    uint32_t x=2166136261u;
    for (unsigned char ch:s) x=(x^ch)*16777619u;
    return x;
}
std::string DriveState::exportModel(uint64_t* snapshotRevision) {
    Model a,b; DriveCfg c; Band l[NB]; GearCounters sum; bool refuted;
    {
        std::lock_guard<std::mutex> g(mu);
        a=model; b=replacement; c=cfg; sum=totals(); refuted=profile==PF_NO;
        for (int i=0;i<NB;++i) l[i]=lad[i];
        if (snapshotRevision) *snapshotRevision=rev;
    }
    std::string text="2213 ";
    auto add=[&](uint64_t k) { text.append(std::to_string(k)); text.push_back(' '); };
    for (float q:c.mid) add(uint64_t(std::lround(q*10000.f)));
    for (const Model* m:{&a,&b}) for (const Bin& z:m->b) {
        add(uint64_t(z.votes)); add(uint64_t(std::lround(z.q*10000.f)));
    }
    for (const Band& z:l) {
        add(uint64_t(z.visits+(z.fwd ? 4 : 0))); add(uint64_t(std::lround(z.q*10000.f))); add(z.link);
    }
    const uint64_t cap=999999999999ull;
    const uint64_t n[16]={sum.g2,sum.gaps,sum.eligible,sum.dash,sum.shown[0],sum.shown[1],sum.shown[2],
        sum.shown[3],sum.shown[4],sum.confirmed,sum.refuted,sum.longGaps,sum.steady,sum.launchOne,
        sum.rankShown,uint64_t(refuted)};
    for (uint64_t k:n) add(std::min(k,cap));
    char tag[9]; std::snprintf(tag,sizeof tag,"%08x",unsigned(integrity(text)));
    return text+tag;
}
bool DriveState::importModel(const std::string& blob) {
    if (blob.size()<12 || blob.size()>512) return false;
    std::string text=blob.substr(0,blob.size()-8);
    char tag[9]; std::snprintf(tag,sizeof tag,"%08x",unsigned(integrity(text)));
    if (blob.substr(text.size())!=tag) return false;
    size_t pos=0;
    auto readBig=[&](size_t digits) -> int64_t {
        int64_t n=0; size_t start=pos;
        while (pos<text.size() && text[pos]>='0' && text[pos]<='9') {
            if (pos-start>=digits) return -1;
            n=n*10+(text[pos++]-'0');
        }
        if (pos==start || pos>=text.size() || text[pos++]!=' ') return -1;
        return n;
    };
    auto read=[&]() { return int(readBig(7)); };
    if (read()!=2213) return false;
    std::lock_guard<std::mutex> g(mu);
    if (up) return false;
    for (float q:cfg.mid) if (read()!=int(std::lround(q*10000.f))) return false;
    Model a,b;
    for (Model* m:{&a,&b}) for (int i=0;i<5;++i) {
        int count=read(), raw=read();
        if (count<0 || count>2 || raw<0 || (!count && raw)) return false;
        float q=raw/10000.f;
        if (count && !profileOK(i+1,q)) return false;
        if (m==&b && count && a.b[i].votes!=2) return false;
        m->b[i]={q,count};
    }
    Band l[NB];
    unsigned present=0;
    for (int i=0;i<NB;++i) {
        const int code=read(), raw=read(), link=read();
        if (code<0 || code>7 || raw<0 || link<0 || link>255) return false;
        const int visits=code&3;
        if (!visits) { if (code || raw || link) return false; continue; }
        const float q=raw/10000.f;
        if (!(q>=15.f && q<=200.f) || (link>>i&1)) return false;
        l[i].q=l[i].saved=q; l[i].visits=visits; l[i].fwd=(code&4)!=0; l[i].link=unsigned(link);
        present|=1u<<i;
    }
    for (int i=0;i<NB;++i) {
        if (l[i].link&~present) return false;
        for (int j=0;j<NB;++j) if ((l[i].link>>j&1u)!=(l[j].link>>i&1u)) return false;
    }
    int64_t n[16];
    for (int64_t& k:n) if ((k=readBig(12))<0) return false;
    if (pos!=text.size() || n[15]>1) return false;
    model=a; replacement=b; lastVote=0; ++rev;
    for (int i=0;i<NB;++i) lad[i]=l[i];
    GearCounters s;
    s.g2=uint64_t(n[0]); s.gaps=uint64_t(n[1]); s.eligible=uint64_t(n[2]); s.dash=uint64_t(n[3]);
    for (int i=0;i<5;++i) s.shown[i]=uint64_t(n[4+i]);
    s.confirmed=uint64_t(n[9]); s.refuted=uint64_t(n[10]); s.longGaps=uint64_t(n[11]);
    s.steady=uint64_t(n[12]); s.launchOne=uint64_t(n[13]); s.rankShown=uint64_t(n[14]);
    base=s; counters=GearCounters{}; totAt=-1;
    rank=Model{}; profile=n[15] ? PF_NO : PF_OPEN; kScale=1;
    refresh(); clearSignals();
    judge(true);
    return true;
}

} // namespace k706
