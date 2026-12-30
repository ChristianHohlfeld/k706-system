// 2.20 Bremse und Gang: Signallogik (drive.cpp) – Claude-Bremse-Gang.md §4, Claude-Pruefung-Astra.md 1.2/5.1,
// Astra K706-Bremse-Gang.md Rev. 2 §4/§6. Nur synthetische Proben (Zeiten in ms, keine Fahrdaten).
#include "../src/drive.h"

namespace {
const char* GKN[] = {"UNBEKANNT", "STAND", "GANG", "AUSGEKUPPELT", "RUECKWAERTS"};
std::string gs(const DriveView& v) {
    std::string s = GKN[v.gearKind];
    if (v.gearKind == GK_GEAR) s += " " + std::to_string(v.gear) + (v.unsure() ? "?" : "");
    return s;
}
/** n Proben im 100-ms-Takt mit festem Verhaeltnis (U/min = ratio * km/h); @return Zeit der letzten Probe. */
int64_t feedRatio(DriveState& s, int64_t t, int n, float kmh, float ratio, int session = 1) {
    for (int i = 0; i < n; i++, t += 100) s.onG2(t, ratio * kmh, kmh, session, false, 0);
    return t - 100;
}
}

static void driveTests() {
    // ---- Einstellungen: ungueltig -> aus bzw. Vorgabe
    check(driveBitParse("24:01") == 0x01 && driveBitParse(" 24:02! ") == 0x102 && driveBitParse("24:0a") == 0x0a, "2.20 Freischaltung: 24:01, 24:02!, 24:0a");
    check(driveBitParse("14:01") == 0 && driveBitParse("24:00") == 0 && driveBitParse("24:1FF") == 0 && driveBitParse("") == 0 && driveBitParse("ja") == 0
          && driveBitParse("24") == 0 && driveBitParse("24:x1") == 0, "2.20 Freischaltung: andere Frames, Maske 0, Unsinn -> aus");
    float m[5];
    check(driveMidsParse("147.1,81.9,54.2,40.2,31.6", m) && std::fabs(m[4] - 31.6f) < 1e-4f, "2.20 Gangmitten: Vorgabewerte gueltig");
    check(driveMidsParse("150 83 55 41 31.2", m) && std::fabs(m[0] - 150) < 1e-4f, "2.20 Gangmitten: Leerzeichen als Trenner");
    check(!driveMidsParse("147.1,81.9,54.2,40.2", m) && !driveMidsParse("147.1,81.9,54.2,40.2,31.6,20", m) && !driveMidsParse("31.6,40.2,54.2,81.9,147.1", m)
          && !driveMidsParse("147.1,81.9,54.2,40.2,38", m) && !driveMidsParse("147,1;81,9;54,2;40,2;31,6", m) && !driveMidsParse("400,81.9,54.2,40.2,31.6", m)
          && !driveMidsParse("147.1,81.9,54.2,40.2,abc", m), "2.20 Gangmitten: zu wenige/viele, steigend, ueberlappende Baender, Komma-Dezimal, ausserhalb -> Vorgabe");
    {
        DriveCfg c = driveCfgParse("24:01", "24:01", "Unsinn", "1");
        check(c.pedal == 1 && c.rev == 0 && !c.midsSet && std::fabs(c.mid[3] - 40.2f) < 1e-4f && c.calibrated, "2.20 Einstellungen: gleiches Bit nicht doppelt, ungueltige Mitten -> Vorgabe");
        DriveCfg d = driveCfgParse("", "", "", "");
        check(d.pedal == 0 && d.rev == 0 && !d.calibrated, "2.20 Standard: Pedal-/R-Bit aus, nicht kalibriert (vor Teil A/B)");
    }
    // ---- Gang qualifizieren: 0/100/200/300/1000 ms im selben Band (Astra §6)
    {
        DriveState s; DriveView v;
        int64_t t = 50000;
        const float R4 = 40.2f;
        s.onG2(t, R4 * 60, 60, 1, false, 0); v = s.view(t);
        check(v.gearKind == GK_UNKNOWN && v.gear == 0, "2.20 Gang: 0 ms -> keine Zahl (" + gs(v) + ")");
        s.onG2(t + 100, R4 * 60, 60, 1, false, 0); s.onG2(t + 200, R4 * 60, 60, 1, false, 0); v = s.view(t + 200);
        check(v.gearKind == GK_UNKNOWN && v.candidate == 4, "2.20 Gang: 100/200 ms -> Kandidat 4, aber keine Zahl (" + gs(v) + ")");
        s.onG2(t + 300, R4 * 60, 60, 1, false, 0); v = s.view(t + 300);
        check(v.gearKind == GK_GEAR && v.gear == 4 && v.unsure(), "2.20 Gang: 300 ms -> ≈4? UNSICHER (" + gs(v) + ")");
        int64_t gearAt = v.gearAt;
        int64_t e = feedRatio(s, t + 400, 6, 60, R4); v = s.view(e);
        check(e == t + 900 && v.unsure(), "2.20 Gang: 900 ms noch UNSICHER");
        s.onG2(t + 1000, R4 * 60, 60, 1, false, 0); v = s.view(t + 1000);
        check(v.gearKind == GK_GEAR && v.gear == 4 && v.stable && !v.unsure() && v.gearAt == gearAt, "2.20 Gang: 1000 ms -> ≈4 GESCHAETZT, kein neuer Gangimpuls (" + gs(v) + ")");
        uint32_t k = v.key();
        s.onG2(t + 1100, 40.9f * 60, 60, 1, false, 0); v = s.view(t + 1100);
        check(v.key() == k && v.stable, "2.20 Gang: schwankendes Verhaeltnis im Band aendert den sichtbaren Schluessel nicht");
    }
    // ---- langsamer Takt: 300 ms allein reichen nicht, es braucht drei Proben im Band
    {
        DriveState s;
        s.onG2(20000, 40.2f * 60, 60, 1, false, 0); s.onG2(20300, 40.2f * 60, 60, 1, false, 0);
        check(s.view(20300).gearKind == GK_UNKNOWN, "2.20 Gang: zwei Proben im 300-ms-Takt -> noch keine Zahl");
        s.onG2(20600, 40.2f * 60, 60, 1, false, 0);
        check(s.view(20600).gearKind == GK_GEAR && s.view(20600).gear == 4, "2.20 Gang: dritte Probe -> ≈4?");
    }
    // ---- vor Teil B: STABIL nur bei <= 3 % Abweichung von der Vorgabe
    {
        DriveState s;
        int64_t e = feedRatio(s, 10000, 20, 60, 40.2f * 1.05f);
        DriveView v = s.view(e);
        check(v.gearKind == GK_GEAR && v.gear == 4 && v.unsure(), "2.20 Gang: 5 % neben der Vorgabe bleibt ≈4? UNSICHER (" + gs(v) + ")");
    }
    // ---- Haltephase: zwei Proben ausserhalb -> alter Gang UNSICHER, hoechstens 600 ms
    {
        DriveState s;
        int64_t t = feedRatio(s, 10000, 15, 60, 40.2f);
        check(s.view(t).stable, "2.20 Haltephase: Ausgang ≈4 stabil");
        float r = 40.2f;
        r *= 1.035f; s.onG2(t += 100, r * 60, 60, 1, false, 0);     // 41,6: noch im Band
        r *= 1.035f; s.onG2(t += 100, r * 60, 60, 1, false, 0);     // 43,1: ausserhalb (1. Probe)
        DriveView v = s.view(t);
        check(v.gearKind == GK_GEAR && v.gear == 4 && !v.held, "2.20 Haltephase: eine Probe ausserhalb -> Gang bleibt");
        r *= 1.035f; s.onG2(t += 100, r * 60, 60, 1, false, 0);     // 44,6: 2. Probe ausserhalb
        v = s.view(t);
        check(v.gearKind == GK_GEAR && v.gear == 4 && v.held && v.unsure(), "2.20 Haltephase: zwei Proben ausserhalb -> ≈4? (" + gs(v) + ")");
        int64_t next = 0; s.view(t + 300, &next);
        check(next <= 300, "2.20 Haltephase: Ende einmal eingeplant (" + std::to_string(next) + " ms)");
        v = s.view(t + 599); check(v.gearKind == GK_GEAR && v.held, "2.20 Haltephase: 599 ms noch gehalten");
        v = s.view(t + 600); check(v.gearKind == GK_UNKNOWN && v.gear == 0, "2.20 Haltephase: nach 600 ms ohne Zahl, vor Teil B UNBEKANNT statt ausgekuppelt (" + gs(v) + ")");
    }
    // ---- Haltephase endet mit neuem Gang: alte und neue Ziffer nie gleichzeitig
    {
        DriveState s;
        int64_t t = feedRatio(s, 10000, 15, 60, 54.2f);
        int64_t g3 = s.view(t).gearAt;
        // Hochschalten 3 -> 4: Kupplung (Verhaeltnis springt) -> harte Entwertung, dann neues Band
        s.onG2(t += 100, 47.f * 60, 60, 1, false, 0);
        DriveView v = s.view(t);
        check(v.gearKind == GK_UNKNOWN, "2.20 Sprung > 4 % je Probe -> Zahl sofort verworfen (" + gs(v) + ")");
        t = feedRatio(s, t + 100, 3, 60, 40.2f); v = s.view(t);
        check(v.gearKind == GK_UNKNOWN, "2.20 neues Band nach 3 Proben, aber erst 200 ms -> noch keine Zahl");
        s.onG2(t += 100, 40.2f * 60, 60, 1, false, 0); v = s.view(t);
        check(v.gearKind == GK_GEAR && v.gear == 4 && v.gearAt == t && v.gearAt != g3, "2.20 neuer Gang ≈4? qualifiziert (Gangimpuls neu)");
    }
    // ---- harte Entwertung: Luecke > 1,5 s, Kombi aus, Sitzungswechsel
    {
        DriveState s;
        int64_t t = feedRatio(s, 10000, 15, 98, 31.5f);
        check(s.view(t).gear == 5, "2.20 Luecke: vorher ≈5");
        check(s.view(t + 1500).gear == 5 && s.view(t + 1501).gearKind == GK_UNKNOWN, "2.20 Luecke > 1,5 s -> UNBEKANNT (ohne neue Probe)");
        int64_t nx = 0; s.view(t + 100, &nx);
        check(nx == 1401, "2.20 Luecke: Frist genau einmal eingeplant (" + std::to_string(nx) + ")");
        s.onG2(t + 2000, 31.5f * 98, 98, 1, false, 0);
        check(s.view(t + 2000).gearKind == GK_UNKNOWN, "2.20 nach der Luecke erneut 300 ms bis zur Zahl");
        DriveState k; int64_t u = feedRatio(k, 10000, 15, 98, 31.5f);
        k.onG2(u + 100, 0, 0, 1, true, 0);
        check(k.view(u + 100).gearKind == GK_UNKNOWN && k.view(u + 100).decel == DS_UNK, "2.20 Kombi aus -> Gang und Verzoegerung unbekannt");
        DriveState w; int64_t x = feedRatio(w, 10000, 15, 98, 31.5f);
        w.onG2(x + 100, 31.5f * 98, 98, 2, false, 0);
        check(w.view(x + 100).gearKind == GK_UNKNOWN, "2.20 Sitzungswechsel -> Zahl verworfen");
    }
    // ---- Stand: 0 -> 4 -> 5 -> 7 km/h (Astra §6), nie N/0/alter Gang
    {
        DriveState s;
        int64_t t = feedRatio(s, 10000, 15, 20, 81.9f);
        check(s.view(t).gear == 2, "2.20 Stand: vorher ≈2");
        s.onG2(t += 100, 800, 2.5f, 1, false, 0);
        DriveView v = s.view(t);
        check(v.gearKind == GK_STAND && v.gear == 0, "2.20 Stand: < 3 km/h -> STAND ohne Zahl (" + gs(v) + ")");
        for (int i = 0; i < 10; i++) s.onG2(t += 100, 790, 0, 1, false, 0);
        check(s.view(t).gearKind == GK_STAND, "2.20 Stand: 0 km/h");
        s.onG2(t += 100, 900, 4, 1, false, 0); check(s.view(t).gearKind == GK_STAND, "2.20 Stand: 4 km/h bleibt STAND");
        s.onG2(t += 100, 1100, 5, 1, false, 0); v = s.view(t);
        check(v.gearKind == GK_UNKNOWN, "2.20 Stand: 5 km/h verlaesst STAND, ohne Band UNBEKANNT (" + gs(v) + ")");
        s.onG2(t += 100, 1030, 7, 1, false, 0); check(s.view(t).gearKind == GK_UNKNOWN, "2.20 Stand: 7 km/h UNBEKANNT (unter 8 km/h keine Zuordnung)");
        DriveState q; int64_t u = 10000;
        for (int i = 0; i < 12; i++) { u += 100; q.onG2(u, 790, 3.5f, 1, false, u - 1000); }
        check(q.view(u).gearKind == GK_STAND, "2.20 Stand: standSince >= 1 s -> STAND");
    }
    // ---- Ausgekuppelt: niedrige Drehzahl beim Rollen (aktiv), zwischen zwei Baendern erst nach Teil B
    {
        DriveState s; int64_t t = 10000;
        s.onG2(t, 870, 38, 1, false, 0); check(s.view(t).gearKind == GK_UNKNOWN, "2.20 Ausgekuppelt: eine Probe reicht nicht");
        s.onG2(t += 100, 870, 38, 1, false, 0); DriveView v = s.view(t);
        check(v.gearKind == GK_COAST && v.gear == 0, "2.20 Ausgekuppelt: 870 U/min bei 38 km/h (22,9 < 29,1) -> ≈ AUSGEKUPPELT ohne Zahl");
        DriveState b; int64_t u = feedRatio(b, 10000, 10, 60, 47.f);
        check(b.view(u).gearKind == GK_UNKNOWN, "2.20 vor Teil B: zwischen zwei Baendern >= 400 ms -> UNBEKANNT");
        DriveState c; DriveCfg cfg; cfg.calibrated = true; c.configure(cfg);
        int64_t w = feedRatio(c, 10000, 4, 60, 47.f); check(c.view(w).gearKind == GK_UNKNOWN, "2.20 nach Teil B: 300 ms zwischen Baendern noch nicht");
        w = feedRatio(c, w + 100, 1, 60, 47.f); check(c.view(w).gearKind == GK_COAST, "2.20 nach Teil B: 400 ms zwischen Baendern -> AUSGEKUPPELT");
        s.onG2(t += 100, 870, 9, 1, false, 0);
        check(s.view(t).gearKind == GK_UNKNOWN, "2.20 Ausgekuppelt: unter 10 km/h nicht mehr (keine Kupplungsstellung behaupten)");
    }
    // ---- Astras Testfaelle (U/min / km/h) und die zwei echten 41/02-Paare (nur Drehzahl/Tempo) -> 5. Gang
    {
        struct C { const char* n; float kmh, rpm; int gear; } cs[] = {
            {"Fussbremse 3090/98", 98, 3090, 5}, {"Verzoegerung 2690/67", 67, 2690, 4}, {"Unsicher 2700/49", 49, 2700, 3},
            {"Zweiter 2290/28", 28, 2290, 2}, {"Erster 2210/15", 15, 2210, 1}, {"Luecke-Hand 2490/62", 62, 2490, 4}};
        for (auto& c : cs) {
            DriveState s; int64_t t = feedRatio(s, 10000, 12, c.kmh, c.rpm / c.kmh);
            DriveView v = s.view(t);
            check(v.gearKind == GK_GEAR && v.gear == c.gear, std::string("2.20 Testfall ") + c.n + " -> ≈" + std::to_string(c.gear) + " (" + gs(v) + ")");
        }
        DriveState s; int64_t t = 10000;
        for (int i = 0; i < 12; i++, t += 100) { if (i % 2) s.onG2(t, 3001, 96.05f, 1, false, 0); else s.onG2(t, 2952, 94.39f, 1, false, 0); }
        DriveView v = s.view(t - 100);
        check(v.gearKind == GK_GEAR && v.gear == 5 && v.stable, "2.20 echte 41/02-Paare (31,27/31,24) -> ≈5 GESCHAETZT (" + gs(v) + ")");
    }
    // ---- Rueckwaerts: nur Signal, Vorrang, Ende nach 300 ms durchgehend 0, keine alte Zahl, Quellenverlust
    {
        DriveState s;
        int64_t t = feedRatio(s, 10000, 15, 12, 147.1f);
        DriveView v = s.view(t);
        check(v.gear == 1 && v.reverse == DS_UNK, "2.20 R: ohne je empfangenes MCU 0x28 unbekannt, Vorwaertsschaetzung laeuft (≈1)");
        s.onMcuReverse(t += 10, 1); v = s.view(t);
        check(v.gearKind == GK_REVERSE && v.gear == 0 && v.reverse == DS_ON && v.revSrc == RS_MCU28, "2.20 R: MCU 0x28 = 1 -> sofort R, keine Zahl");
        t = feedRatio(s, t + 90, 10, 6, 147.1f); v = s.view(t);
        check(v.gearKind == GK_REVERSE, "2.20 R: Verhaeltnis wie 1. Gang aendert nichts (R hat Vorrang)");
        s.onMcuReverse(t += 10, 0);
        check(s.view(t + 299).gearKind == GK_REVERSE, "2.20 R: 299 ms nach 0 noch R");
        int64_t nx = 0; s.view(t + 100, &nx); check(nx == 200, "2.20 R: Ende genau eingeplant (" + std::to_string(nx) + ")");
        v = s.view(t + 300);
        check(v.gearKind != GK_REVERSE && v.gear == 0 && v.reverse == DS_OFF, "2.20 R: nach 300 ms durchgehend 0 aus, keine alte Vorwaertszahl (" + gs(v) + ")");
        s.onMcuReverse(t + 400, 1); s.onMcuReverse(t + 450, 0); s.onMcuReverse(t + 500, 1);
        check(s.view(t + 800).gearKind == GK_REVERSE, "2.20 R: neue 1 verwirft die Ausschaltfrist");
        s.link(1, true, true);
        v = s.view(t + 800);
        check(v.reverse == DS_UNK && v.gearKind != GK_REVERSE, "2.20 R: Neuverbindung mcu_service -> unbekannt, kein stehendes R");
        s.onMcuReverse(t + 900, 1); check(s.view(t + 900).gearKind == GK_REVERSE, "2.20 R: frischer Wert nach Neuverbindung gilt");
        s.link(1, true, false); check(s.view(t + 950).reverse == DS_UNK, "2.20 R: ACC aus -> unbekannt");
        s.link(1, true, true); check(s.view(t + 960).reverse == DS_UNK, "2.20 R: ACC wieder an -> alter Wert bleibt ungueltig");
        DriveState z; int64_t u = 10000;
        for (int i = 0; i < 12; i++) z.onG2(u += 100, 790, 0, 1, false, 0);
        z.onMcuReverse(u, 1);
        check(z.view(u).gearKind == GK_REVERSE, "2.20 R: auch bei 0 km/h (Vorrang vor STAND)");
    }
    // ---- 0x24 vor Teil A: reine Protokolldaten (Spur nach dem Mitschnitt 27.12.: 04 -> 07 -> 04 -> 06 -> 04)
    {
        DriveState s; int64_t t = 10000;
        s.onCan(t); s.onBody1(t, true);
        bool anyRed = false, anyR = false; int seen = 0;
        const int seq[] = {0x04, 0x07, 0x07, 0x04, 0x06, 0x04, 0x00};
        for (int b : seq) {
            t += 1000; s.onCan(t); s.onBody24(t, b); if (b == 0x07) s.onBody1(t, false);
            for (int k = 0; k < 400; k += 50) { DriveView v = s.view(t + k); anyRed |= v.brake == BK_PEDAL_ON || v.brake == BK_PEDAL_OFF || v.pedal != DS_UNK; anyR |= v.reverse == DS_ON; seen++; }
        }
        DriveView v = s.view(t);
        check(!anyRed && !anyR && seen == 56, "2.20 vor Teil A: 0x24 = 07/06 -> weder Pedal (rot/geloest) noch R");
        check(v.body24 == 0 && v.hand == DS_OFF, "2.20 vor Teil A: Rohbyte nur fuer das Protokoll, Handbremse aus 41/01 geloest");
    }
    // ---- nach Freischaltung (k706_drive_pedal 24:01, k706_drive_rueck 24:02): Pedal und R getrennt, 150 ms Entprellung
    {
        DriveState s; s.configure(driveCfgParse("24:01", "24:02", "", ""));
        int64_t t = 10000; s.onCan(t);
        s.onBody24(t, 0x04); DriveView v = s.view(t);
        check(v.pedal == DS_OFF && v.brake == BK_PEDAL_OFF && v.reverse == DS_OFF, "2.20 Teil A: Bit 0 = 0 -> PEDAL GELOEST");
        s.onBody24(t += 1000, 0x05); v = s.view(t);
        check(v.pedal == DS_ON && v.brake == BK_PEDAL_ON && v.pedalAt == t, "2.20 Teil A: Pedalbit 1 -> sofort AN (Bremsimpuls)");
        int64_t on = t;
        s.onBody24(t += 50, 0x04); check(s.view(t + 100).pedal == DS_ON, "2.20 Teil A: 100-ms-Aussetzer -> bleibt AN");
        s.onBody24(t += 100, 0x05); check(s.view(t + 400).pedal == DS_ON && s.view(t + 400).pedalAt == on, "2.20 Teil A: neue 1 verwirft den Timer, kein neuer Impuls");
        s.onBody24(t += 500, 0x04);
        check(s.view(t + 149).pedal == DS_ON && s.view(t + 150).pedal == DS_OFF, "2.20 Teil A: erst nach 150 ms durchgehend 0 geloest");
        s.onBody24(t += 1000, 0x06); v = s.view(t);
        check(v.reverse == DS_ON && v.revSrc == RS_CAN24 && v.pedal == DS_OFF, "2.20 Teil A: R aus 0x24 Bit 1, Pedal unabhaengig");
        s.onBody24(t += 1000, 0x07); v = s.view(t);
        check(v.reverse == DS_ON && v.pedal == DS_ON, "2.20 Teil A: 0x07 -> R und Pedal gleichzeitig");
        // Verbindung tot: CAN > 5 s still und Wert > 10 s alt -> sofort unbekannt
        v = s.view(t + 10001);
        check(v.pedal == DS_UNK && v.reverse == DS_UNK && v.brake == BK_NONE, "2.20 Teil A: CAN-Verbindung tot -> Pedal und R unbekannt");
        // lebende Verbindung haelt den in ihr spontan gesendeten Wert (Kombi.heldValid); ein Wert von vor der Verbindung nicht
        int64_t u = t + 20000;
        s.onCan(u); s.onBody24(u + 10, 0x05);
        for (int64_t w = u + 1000; w <= u + 30000; w += 1000) s.onCan(w);
        check(s.view(u + 30000).pedal == DS_ON, "2.20 Teil A: lebende Verbindung haelt den letzten 0x24-Wert");
        DriveState o; o.configure(driveCfgParse("24:01", "", "", ""));
        o.onCan(1000); o.onBody24(1000, 0x05);
        for (int64_t w = 8000; w <= 30000; w += 1000) o.onCan(w);
        check(o.view(30000).pedal == DS_UNK, "2.20 Teil A: Wert aus einer frueheren Verbindung gilt nach 10 s nicht mehr");
    }
    // ---- Handbremse: 41/01 & 0x20 sofort, 0x40 ohne Wirkung, > 10 s -> unbekannt, Kombi aus -> unbekannt
    {
        DriveState s; int64_t t = 10000;
        s.onBody1(t, true); check(s.view(t).hand == DS_ON, "2.20 Handbremse an sofort");
        s.onBody1(t += 1000, false); check(s.view(t).hand == DS_OFF, "2.20 Handbremse geloest sofort");
        check(s.view(t + 10000).hand == DS_OFF && s.view(t + 10001).hand == DS_UNK, "2.20 Handbremse: aelter als 10 s -> unbekannt (nie geloest)");
        s.onBody1(t += 1000, true); s.onG2(t, 0, 0, 1, true, 0);
        check(s.view(t).hand == DS_UNK, "2.20 Handbremse: Kombi aus -> unbekannt");
    }
    // ---- Verzoegerung: genau -2,0 fuer 300 ms an, genau -1,2 haelt, > -1,2 fuer 400 ms aus (Astra §6)
    {
        DriveState s; int64_t t = 10000; float v0 = 60;
        for (int i = 0; i < 5; i++) s.onG2(t += 100, 40.2f * v0, v0, 1, false, 0);
        check(s.view(t).decel == DS_OFF && s.view(t).brake == BK_NONE, "2.20 Verzoegerung: konstante Fahrt -> aus, PEDAL —");
        int64_t t0 = t; float v = v0;
        for (int i = 0; i < 2; i++) { v -= 0.72f; s.onG2(t += 100, 40.2f * v, v, 1, false, 0); }
        check(s.view(t).decel == DS_OFF, "2.20 Verzoegerung: -2,0 fuer 200 ms -> noch nicht");
        v -= 0.72f; s.onG2(t += 100, 40.2f * v, v, 1, false, 0);
        DriveView w = s.view(t);
        check(t - t0 == 300 && w.decel == DS_ON && w.brake == BK_DECEL && w.pedal == DS_UNK, "2.20 Verzoegerung: genau -2,0 fuer 300 ms -> gelb VERZOEGERUNG, kein Pedal");
        for (int i = 0; i < 6; i++) { v -= 0.432f; s.onG2(t += 100, 40.2f * v, v, 1, false, 0); }
        check(s.view(t).decel == DS_ON, "2.20 Verzoegerung: genau -1,2 fuer 600 ms -> bleibt");
        int64_t t1 = t;
        for (int i = 0; i < 3; i++) { v -= 0.36f; s.onG2(t += 100, 40.2f * v, v, 1, false, 0); }
        check(s.view(t).decel == DS_ON, "2.20 Verzoegerung: -1,0 erst 300 ms -> bleibt");
        v -= 0.36f; s.onG2(t += 100, 40.2f * v, v, 1, false, 0);
        check(s.view(t).decel == DS_OFF && t - t1 == 400, "2.20 Verzoegerung: > -1,2 fuer 400 ms -> aus (PEDAL —)");
        DriveState o; int64_t u = 10000; float x = 60;
        for (int i = 0; i < 5; i++) o.onG2(u += 100, 2400, x, 1, false, 0);
        o.onG2(u += 100, 2400, x - 3, 1, false, 0);
        o.onG2(u += 100, 2400, x - 3, 1, false, 0); o.onG2(u += 100, 2400, x - 3, 1, false, 0); o.onG2(u += 100, 2400, x - 3, 1, false, 0);
        check(o.view(u).decel == DS_OFF, "2.20 Verzoegerung: einzelner Ausreisser (Median) -> keine Anzeige");
        DriveState l; int64_t y = 10000;
        for (int i = 0; i < 5; i++) l.onG2(y += 100, 900, 4, 1, false, 0);
        check(l.view(y).decel == DS_UNK && l.view(y).brake == BK_NONE, "2.20 Verzoegerung: unter 5 km/h unbekannt");
    }
    // ---- Ruhezustand: keine Frist ausser Datenluecke/Handbremse (kein Abfragetakt)
    {
        DriveState s; int64_t t = feedRatio(s, 10000, 15, 98, 31.5f); s.onBody1(t, false);
        int64_t nx = 0; s.view(t, &nx);
        check(nx == 1501, "2.20 Ruhe: naechste Frist = Datenluecke (" + std::to_string(nx) + " ms)");
        DriveState e; e.view(1000, &nx);
        check(nx == INT64_MAX, "2.20 Ruhe ohne Daten: keine Frist");
    }
    // ---- durch die echte CAN-Auswertung (car().onMcu): 41/02, 41/01, 0x24, MCU 0x28
    {
        car().reset();
        DriveCfg def; drive().configure(def);
        int64_t t = 2000000;
        auto g2r = [&](int64_t now, float kmh, int rpm) {
            int sp = (int)std::lround(kmh * 100), vv = 1410, rt = 85;
            carFrame(now, 0x41, {2, rpm >> 8, rpm & 0xff, sp >> 8, sp & 0xff, vv >> 8, vv & 0xff, (rt >> 8) & 0xff, rt & 0xff, 0x01, 0xe2, 0x40, 38});
        };
        for (int i = 0; i < 12; i++) g2r(t += 100, 98, 3090);
        carFrame(t, 0x41, {1, 0x20});
        carFrame(t, 0x24, {0x07, 0x00});
        DriveView v = drive().view(t);
        check(v.gearKind == GK_GEAR && v.gear == 5 && v.hand == DS_ON && v.brake == BK_NONE && v.reverse == DS_UNK && v.body24 == 7,
              "2.20 CAN-Pfad: 41/02 -> ≈5, 41/01 0x20 -> Handbremse, 0x24 = 07 ohne Freischaltung -> kein Pedal/R");
        carFrame(t + 50, 0x41, {1, 0x40});
        check(drive().view(t + 50).hand == DS_OFF, "2.20 CAN-Pfad: nur 0x40 (Waschwasser) -> Handbremse aus");
        uint8_t r1[] = {0x28, 1}; car().onMcu(r1, 2, t + 60);
        check(drive().view(t + 60).gearKind == GK_REVERSE, "2.20 MCU-Pfad: 0x28 = 1 -> R");
        uint8_t acc[] = {0x24, 0}; car().onMcu(acc, 2, t + 70);
        check(drive().view(t + 70).gearKind == GK_REVERSE, "2.20 MCU 0x24 ist ACC, kein Rueckwaertssignal");
        car().reset();
        check(drive().view(t + 80).gearKind == GK_UNKNOWN && drive().view(t + 80).reverse == DS_UNK, "2.20 car().reset -> alles unbekannt");
    }
}

// ---- 2.20 Darstellung: Pedal vor Teil A nie rot (echte CAN-Auswertung -> Painter), Ruhebild-Zwischenspeicher, Impulse
static int lampRedPx(const std::vector<uint8_t>& px, int l, int t, int r, int b) {
    int n = 0;
    for (int y = t; y < b; y++) for (int x = l; x < r; x++) {
        const uint8_t* q = &px[((size_t)(719 - y) * 1280 + x) * 4];
        if (q[0] > 180 && q[1] < 60 && q[2] < 90) n++;
    }
    return n;
}
static void driveRenderTests() {
    if (!flowGl()) { check(false, "2.20 Darstellung: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "2.20 Darstellung: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef tex = g.makeTarget(1280, 720, 0);
    // Bremsfelder (logisch 1280, Astra-Huelle x 1,25)
    static const int BR[3][4] = {{873, 86, 1244, 184}, {295, 80, 605, 155}, {935, 450, 1250, 560}};
    static const char* FAMN[3] = {"Apex", "Maxim", "Nitro"};
    auto g2 = [](int64_t t, float kmh, float ratio) {
        int sp = (int)std::lround(kmh * 100), rpm = (int)std::lround(kmh * ratio), v = 1410, rt = 85;
        carFrame(t, 0x41, {2, rpm >> 8, rpm & 0xff, sp >> 8, sp & 0xff, v >> 8, v & 0xff, (rt >> 8) & 0xff, rt & 0xff, 0x01, 0xe2, 0x40, 38});
    };
    for (int fam = 0; fam < 3; fam++) for (int night = 0; night < 2; night++) {
        std::string nm = std::string("2.20 ") + FAMN[fam] + (night ? " Dunkel" : " Hell");
        car().reset();
        drive().configure(DriveCfg());          // Auslieferung: Pedal- und R-Bit aus (vor Teil A)
        drive().link(1, true, true);
        int64_t t0 = elapsed() - 2500;
        for (int i = 0; i < 25; i++) {
            int64_t t = t0 + i * 100;
            g2(t, 60, 40.2f);
            carFrame(t + 1, 0x24, {0x07, 0x00});  // beide Bits gesetzt: vor Teil A reine Protokolldaten
            carFrame(t + 2, 0x41, {1, 0x00});     // Handbremse aus
        }
        Painter p(g, F); p.prefs.family = fam; p.prefs.theme = night ? 2 : 1; p.prefs.flow = FLOW_OFF;
        { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, true, 0); }
        DriveView v = drive().view(elapsed());
        std::vector<uint8_t> px = readTarget(tex.get());
        int red = lampRedPx(px, BR[fam][0], BR[fam][1], BR[fam][2], BR[fam][3]);
        check(v.brake != BK_PEDAL_ON && v.gearKind == GK_GEAR && v.gear == 4 && v.reverse != DS_ON && red == 0,
              nm + ": 0x24 = 0x07 vor Teil A -> kein rotes Pedal, kein R (" + std::to_string(red) + " rote Pixel, " + drive().describe(elapsed()) + ")");
        // Gegenprobe: nach Freischaltung (Teil A) ist das Pedal rot
        drive().configure(driveCfgParse("24:01", "", "", ""));
        int64_t t = elapsed() - 20;
        g2(t - 5, 60, 40.2f); carFrame(t, 0x24, {0x01, 0x00});
        { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, true, 0); }
        px = readTarget(tex.get());
        int red2 = lampRedPx(px, BR[fam][0], BR[fam][1], BR[fam][2], BR[fam][3]);
        check(drive().view(elapsed()).brake == BK_PEDAL_ON && red2 > 400, nm + ": Gegenprobe nach Freischaltung -> rotes Pedal (" + std::to_string(red2) + " Pixel)");
    }
    car().reset();
    drive().configure(DriveCfg());
    {
        // Ruhebild-Zwischenspeicher: gleicher sichtbarer Zustand -> kein Neuaufbau; Wechsel -> genau das betroffene Feld
        Painter p(g, F); p.prefs.family = FAM_NITRO; p.prefs.theme = 2; p.prefs.flow = FLOW_VIVID;
        p.hasPreviewDrive = true;
        DriveView v; v.gearKind = GK_GEAR; v.gear = 3; v.stable = true; v.brake = BK_NONE; v.hand = DS_OFF; v.gearAt = 1; v.pedalAt = 1;
        p.previewDrive = v;
        auto frame = [&] { Canvas c(g, 1280, 720, tex.get()); return p.draw(c, 1280, 720, true, 0); };
        for (int i = 0; i < 5; i++) frame();
        check(p.driveTexBuilds == 2, "2.20 Ruhebilder: zwei Felder, fuenf Bilder -> 2 Aufbauten (" + std::to_string(p.driveTexBuilds) + ")");
        p.previewDrive.ratio = 41.f; p.previewDrive.candidate = 4; p.previewDrive.accel = -1.f;   // nur Diagnosewerte
        for (int i = 0; i < 3; i++) frame();
        check(p.driveTexBuilds == 2, "2.20 Ruhebilder: Verhaeltnis/Kandidat/Beschleunigung loesen keinen Neuaufbau aus");
        p.previewDrive.hand = DS_ON; frame(); frame();
        check(p.driveTexBuilds == 3, "2.20 Ruhebilder: Handbremse an -> nur das Bremsfeld neu (" + std::to_string(p.driveTexBuilds) + ")");
        p.prefs.theme = 1; frame();
        check(p.driveTexBuilds == 5, "2.20 Ruhebilder: Moduswechsel -> beide Felder neu");
        // Impulse: nur ein neu qualifizierter Vorwaertsgang bzw. Pedal AN; Handbremse/Stand/R ohne Impuls
        check(!p.driveFxRunning(), "2.20 Impuls: Ruhe ohne Ausloeser");
        p.previewDrive.gearAt = elapsed(); frame();
        check(p.driveFxRunning(), "2.20 Impuls: neu qualifizierter Gang startet den Gangimpuls");
        int64_t nx = frame();
        check(nx <= 33, "2.20 Impuls: hoechstens 30 Bilder/s waehrend des Impulses (" + std::to_string(nx) + " ms)");
        std::this_thread::sleep_for(std::chrono::milliseconds(360));
        frame();
        check(!p.driveFxRunning(), "2.20 Impuls: nach 340 ms (Nitro) beendet, danach Ruhebild");
        p.previewDrive.gearAt = elapsed(); p.previewDrive.gearKind = GK_REVERSE; frame();
        check(!p.driveFxRunning(), "2.20 Impuls: R loescht den Gangimpuls (kein Uebergangsbild mit alter Ziffer)");
        p.previewDrive.gearKind = GK_GEAR; p.previewDrive.hand = DS_OFF; p.previewDrive.brake = BK_DECEL; frame();
        check(!p.driveFxRunning(), "2.20 Impuls: Verzoegerung/Handbremse ohne Impuls");
        p.previewDrive.brake = BK_PEDAL_ON; p.previewDrive.pedalAt = elapsed(); frame();
        check(p.driveFxRunning(), "2.20 Impuls: bestaetigtes Pedal AN startet den Pedalimpuls");
        p.hidden(); p.previewDrive.pedalAt = elapsed(); p.previewDrive.gearAt = elapsed() + 1; frame();
        check(!p.driveFxRunning(), "2.20 Impuls: nach Rueckkehr (verborgen) keine alten Impulse");
        p.prefs.flow = FLOW_OFF; p.previewDrive.gearAt = elapsed() + 2; frame();
        check(!p.driveFxRunning(), "2.20 Impuls: Bewegung Aus -> nur Endbild");
    }
}

// ---- 2.20 Geometrie (Astra §2/§6): alle Zustaende und Impulsphasen innerhalb der Huellen; Maxim-Fahrbahn und Nitro-Limitzone frei
static bool inPoly(const float (*p)[2], int n, float x, float y) {
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++)
        if (((p[i][1] > y) != (p[j][1] > y)) && x < (p[j][0] - p[i][0]) * (y - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0]) in = !in;
    return in;
}
static void driveGeometryTests() {
    if (!flowGl()) { check(false, "2.20 Geometrie: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "2.20 Geometrie: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef tex = g.makeTarget(1280, 720, 0);
    // Maxim-Fahrbahn.json (1024er Raster)
    static const float POLY[6][2] = {{481.857391f, 269.6f}, {888, 269.6f}, {888, 376.8f}, {493.6f, 376.8f}, {436, 404}, {416.8f, 404}};
    static const float LANE[7][2] = {{652, 270.4f}, {680.8f, 270.4f}, {846.739896f, 376.8f}, {493.6f, 376.8f}, {436, 404}, {416.8f, 404}, {434.276611f, 367.895624f}};
    static const float FLOW[6][2] = {{550.4f, 128}, {888, 128}, {888, 376.8f}, {493.6f, 376.8f}, {436, 404}, {416.8f, 404}};
    // erlaubte Huellen [l, t, r, b] im 1024er Raster je Familie (Gang, Bremse)
    static const float HULL[3][2][4] = {
        {{0, 64, 410, 150}, {600, 64, 1024, 150}},            // Apex: oberste 64 px frei, 8 px bis zur Tankuhr (y151)
        {{140, 342, 413, 398}, {234, 65, 539, 126}},          // Maxim: Astra-Hosttestgrenzen
        {{0, 330, 400, 448}, {700, 330, 1024, 448}}};         // Nitro: Kontur und Schatten bis hoechstens y448 (Dock ab 458)
    static const char* FAMN[3] = {"Apex", "Maxim", "Nitro"};
    std::vector<DriveView> gears, brakes;
    for (int k : {GK_UNKNOWN, GK_STAND, GK_COAST, GK_REVERSE}) { DriveView v; v.gearKind = k; gears.push_back(v); }
    for (int gr = 1; gr <= 5; gr++) for (int st = 0; st < 2; st++) { DriveView v; v.gearKind = GK_GEAR; v.gear = gr; v.stable = st; gears.push_back(v); }
    for (int b : {BK_NONE, BK_DECEL, BK_PEDAL_ON, BK_PEDAL_OFF}) for (int h : {DS_UNK, DS_OFF, DS_ON}) { DriveView v; v.brake = b; v.hand = h; brakes.push_back(v); }
    for (int fam = 0; fam < 3; fam++) for (int night = 0; night < 2; night++) {
        Painter p(g, F); p.prefs.family = fam; p.prefs.theme = night ? 2 : 1; p.prefs.flow = FLOW_VIVID;
        { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, false, 0); }
        for (int br = 0; br < 2; br++) {
            float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f; int inLane = 0, inLimit = 0, n = 0;
            const std::vector<DriveView>& vs = br ? brakes : gears;
            for (const DriveView& v : vs) for (float u : {0.1f, 0.3f, 0.5f, 0.7f, 0.9f, 1.f}) {
                Canvas c(g, 1280, 720, tex.get());
                c.begin(); c.clear(0);
                p.driveFieldTest(c, v, br != 0, u, FLOW_VIVID, fam == FAM_NITRO);   // Nitro: mit eingeblendetem Tempolimit
                c.end();
                std::vector<uint8_t> px = readTarget(tex.get());
                n++;
                for (int y = 0; y < 720; y++) for (int x = 0; x < 1280; x++) {
                    if (px[((size_t)(719 - y) * 1280 + x) * 4 + 3] < 8) continue;
                    float X = x / 1.25f, Y = y / 1.25f, Xc = (x + 0.5f) / 1.25f, Yc = (y + 0.5f) / 1.25f;
                    l = std::min(l, X); t = std::min(t, Y); r = std::max(r, (x + 1) / 1.25f); b = std::max(b, (y + 1) / 1.25f);
                    if (fam == FAM_MAXIM && (inPoly(POLY, 6, Xc, Yc) || inPoly(LANE, 7, Xc, Yc) || inPoly(FLOW, 6, Xc, Yc))) inLane++;
                    if (fam == FAM_NITRO && Xc >= 660 && Xc <= 755 && Yc >= 251 && Yc <= 379) inLimit++;
                }
            }
            const float* H = HULL[fam][br];
            char buf[160]; snprintf(buf, sizeof buf, "[%.1f, %.1f, %.1f, %.1f]", l, t, r, b);
            std::string nm = std::string("2.20 Geometrie ") + FAMN[fam] + (night ? " Dunkel " : " Hell ") + (br ? "Bremse" : "Gang");
            printf("  info %s: Huelle %s\n", nm.c_str(), buf);
            check(l >= H[0] && t >= H[1] && r <= H[2] && b <= H[3], nm + ": " + std::to_string(n) + " Bilder in der Huelle " + buf);
            if (fam == FAM_MAXIM) check(inLane == 0, nm + ": kein Pixel in Fahrbahn-/Schutz-/Flow-Polygon (" + std::to_string(inLane) + ")");
            if (fam == FAM_NITRO) check(inLimit == 0, nm + ": Tempolimit-Zone frei (" + std::to_string(inLimit) + ")");
        }
    }
}
