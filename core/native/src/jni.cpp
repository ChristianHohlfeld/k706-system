// JNI-Bruecke fuer local.k706.guard.Native. Jeder Einstieg laeuft in einem Absturzbereich (crash.h), damit ein
// nativer Fehler beim naechsten Start genau diesen Bereich auf den Java-Rueckfall schaltet.
#include <android/native_window_jni.h>
#include <jni.h>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <future>
#include <string>
#include <vector>
#include "car.h"
#include "drive.h"
#include "model_store.h"
#include "crash.h"
#include "dedup.h"
#include "fft.h"
#include "k706.h"
#include "limit.h"
#include "live.h"
#include "fluid.h"
#include "renderer.h"
#include "torque.h"
#include "tripmap.h"
#include "minimap.h"
#include "ortung.h"
#include "painter.h"

using namespace k706;

static JavaVM* g_vm = nullptr;
static jclass g_cls = nullptr;
static jmethodID g_onCommand = nullptr;

#define FN(ret, name) extern "C" JNIEXPORT ret JNICALL Java_local_k706_guard_Native_##name

static std::string str(JNIEnv* e, jstring s) {
    if (!s) return "";
    const char* c = e->GetStringUTFChars(s, nullptr);
    std::string r = c ? c : "";
    if (c) e->ReleaseStringUTFChars(s, c);
    return r;
}

static std::vector<std::string> strs(JNIEnv* e, jobjectArray a) {
    std::vector<std::string> r;
    if (!a) return r;
    jsize n = e->GetArrayLength(a);
    for (jsize i = 0; i < n; i++) {
        jstring s = (jstring)e->GetObjectArrayElement(a, i);
        r.push_back(str(e, s));
        if (s) e->DeleteLocalRef(s);
    }
    return r;
}

/** Modifiziertes UTF-8 (JNI) ist fuer BMP-Zeichen ohne U+0000 identisch mit UTF-8; Ersatzpaare sind selten (Emoji in App-Namen). */
static jstring jstr(JNIEnv* e, const std::string& s) { return e->NewStringUTF(s.c_str()); }

jint JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    JNIEnv* e = nullptr;
    if (vm->GetEnv((void**)&e, JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    jclass c = e->FindClass("local/k706/guard/Native");
    if (!c) return JNI_ERR;
    g_cls = (jclass)e->NewGlobalRef(c);
    g_onCommand = e->GetStaticMethodID(c, "onCommand", "(IILjava/lang/String;)V");
    return JNI_VERSION_1_6;
}

static JNIEnv* renderEnv() {
    static thread_local JNIEnv* env = nullptr;
    if (!env && g_vm) {
        JavaVMAttachArgs a{JNI_VERSION_1_6, const_cast<char*>("k706-render"), nullptr};
#if defined(__ANDROID__)
        if (g_vm->AttachCurrentThread(&env, &a) != JNI_OK) env = nullptr;
#else
        if (g_vm->AttachCurrentThread((void**)&env, &a) != JNI_OK) env = nullptr;   // Host-JVM (Tests)
#endif
    }
    return env;
}

// ------------------------------------------------------------------ Start
/**
 * false = Absturzschutz nicht installierbar (sigaction-Fehler): dann startet nichts, die Huelle bleibt bei Java.
 * v2.6.2: versionCode landet in jeder Absturzmarkierung (alte Markierungen sperren keine neu installierte Version).
 */
FN(jboolean, nInit)(JNIEnv* e, jclass, jstring marker, jstring fontDir, jboolean render, jint versionCode) {
    std::string m = str(e, marker);
    if (m.empty() || !crashInstall(m.c_str(), versionCode)) return JNI_FALSE;
    if (render) {
        Renderer& r = Renderer::get();
        r.onThreadStart = [] { renderEnv(); };
        r.sink = [](int cmd, int arg, const std::string& s) {
            JNIEnv* env = renderEnv();
            if (!env || !g_cls || !g_onCommand) return;
            jstring js = jstr(env, s);
            DomainScope java(DOM_NONE);          // Java-Code ist kein nativer Absturz (VM-eigene Signale durchlassen)
            env->CallStaticVoidMethod(g_cls, g_onCommand, (jint)cmd, (jint)arg, js);
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(js);
        };
        r.start(str(e, fontDir));
    }
    return JNI_TRUE;
}

/** Echter Speicherzugriffsfehler in libk706 (domain 0 = Thread ohne Bereichszuordnung). */
FN(void, crashTest)(JNIEnv*, jclass, jint domain) {
    DomainScope ds(domain);
    KLOGW("Absturztest Bereich %d", domain);
    static volatile uintptr_t zero = 0;
    *(volatile int*)zero = 1;
    raise(SIGSEGV);
}

// ------------------------------------------------------------------ Fahrzeugdaten
static const int UI_EV = EV_MCU | EV_G1 | EV_G2 | EV_G3 | EV_DOORS;
static FrameDedup mcuDedup;

FN(jint, onMcu)(JNIEnv* e, jclass, jbyteArray b) {
    DomainScope ds(DOM_DATA);
    if (!b) return 0;
    jsize n = e->GetArrayLength(b);
    if (n <= 0 || n > 4096) return 0;
    uint8_t buf[4096];
    e->GetByteArrayRegion(b, 0, n, (jbyte*)buf);
    int64_t now = elapsed();
    const bool home = Renderer::get().mode() == Painter::HOME;
    // Compare at receipt time before refreshing timestamps: identical values after
    // expiry must wake the display even if the previous message had the same key.
    const uint64_t before = home ? astraShownKey(car().snapshot(), drive().view(now).key(), now, astraDataGate().pbelt.load(), astraDataGate().pseat.load()) : 0;
    int ev = car().onMcu(buf, n, now);
    // v2.11 (Gegencheck 12): byte-identische Wiederholungen ohne Fahrdaten-/Tuergruppe wecken den Renderer nicht (dedup.h)
    bool rep = mcuDedup.repeat(buf, n, now);
    if ((ev & UI_EV) && (!rep || (ev & (EV_G1 | EV_G2 | EV_G3 | EV_DOORS)))) {
        // 2.21 Stand = kein Bild: auf HOME weckt eine Meldung den Renderer nur, wenn sich ein ANGEZEIGTER Wert geaendert hat
        if (Renderer::get().mode() != Painter::HOME) { astraDataGate().reset(); Renderer::get().dataChanged(); }
        else {
            uint64_t after = astraShownKey(car().snapshot(), drive().view(now).key(), now, astraDataGate().pbelt.load(), astraDataGate().pseat.load());
            bool changed = astraDataGate().changed(after);
            if (changed || (home && before != after)) Renderer::get().dataChanged();
        }
    }
    return ev;
}

// 2.21 Minimap: juengster Standort nur im RAM (kein Log, keine Datei); Render-Thread liest ihn nur bei sichtbarer Karte
FN(void, homeFix)(JNIEnv*, jclass, jlong fixT, jdouble lat, jdouble lon, jfloat kmh, jfloat course, jfloat acc, jboolean handy, jfloat kursAcc, jfloat tempoAcc) {
    DomainScope ds(DOM_DATA);
    homePosSet(fixT, lat, lon, kmh, course, acc, handy, kursAcc, tempoAcc);
    if (Renderer::get().mode() == Painter::HOME || Renderer::get().mode() == Painter::MAP) Renderer::get().dataChanged();
}
/** 2.22.4: Drehsensor, falls vorhanden (eigener Thread in Java). */
FN(void, onDreh)(JNIEnv*, jclass, jboolean dreh, jlong tMs, jfloat x, jfloat y, jfloat z) { drehsensor().neu(dreh, tMs, x, y, z); }
/** 2.22.3: Gelerntes der Ortung (Wirkung des Lenkrads, Abgleich des Tachos; kein Ort) laden und lesen. */
FN(void, ortungLaden)(JNIEnv* e, jclass, jstring s) { ortungLaden(str(e, s)); }
FN(jstring, ortungGelernt)(JNIEnv* e, jclass) { return jstr(e, ortungGelernt()); }
FN(void, onGps)(JNIEnv*, jclass, jlong fixT, jfloat kmh, jfloat acc, jfloat bearing, jfloat bearingAcc, jfloat latAcc, jlong latAt, jfloat speedAcc) {
    DomainScope ds(DOM_DATA);
    car().onGps(fixT, kmh, acc, bearing, bearingAcc, latAcc, latAt, elapsed());
    limitWarn().onGps(fixT, kmh, acc, speedAcc);
    Renderer::get().dataChanged();
}

/** 2.20 Bremse und Gang: Einstellungen k706_drive_pedal, k706_drive_rueck, k706_gang_mitten, k706_gang_kalibriert (Rohtexte). */
FN(void, driveConfig)(JNIEnv* e, jclass, jstring pedal, jstring rev, jstring mids, jstring cal) {
    DomainScope ds(DOM_DATA);
    DriveCfg c = driveCfgParse(str(e, pedal), str(e, rev), str(e, mids), str(e, cal));
    DriveCfg o = drive().config();
    bool same = c.pedal == o.pedal && c.rev == o.rev && c.calibrated == o.calibrated;
    for (int i = 0; i < 5; i++) same = same && c.mid[i] == o.mid[i];
    if (same) return;
    drive().configure(c);
    Renderer::get().dataChanged();
}

/** 2.20: mcu_service-Verbindung (gen je Neuverbindung) und ACC – Gueltigkeit des Rueckwaertssignals MCU 0x28. */
FN(void, driveLink)(JNIEnv*, jclass, jint gen, jboolean up, jboolean acc) {
    DomainScope ds(DOM_DATA);
    drive().link(gen, up, acc);
}

/** 2.20: Zustand fuer /state (Zustaende, Quellen, Verhaeltnis, Rohbyte 0x24). */
FN(jstring, driveState)(JNIEnv* e, jclass) {
    DomainScope ds(DOM_DATA);
    return jstr(e, drive().describe(elapsed()));
}

// Called only by the single private model worker; never by rendering or CAN callbacks.
FN(jboolean, driveModel)(JNIEnv* e,jclass,jstring path,jboolean load) {
    DomainScope ds(DOM_DATA);
    static uint64_t saved=UINT64_MAX;
    std::string file=str(e,path);
    if(load) {
        std::string blob;
        bool ok=loadModelFile(file,blob) && drive().importModel(blob);
        saved=drive().revision();return ok;
    }
    if(saved==drive().revision())return true;
    uint64_t revision=0;std::string blob=drive().exportModel(&revision);
    if(!saveModelFile(file,blob))return false;
    saved=revision;return true;
}
FN(jstring, driveGlyph)(JNIEnv* e,jclass) {
    DomainScope ds(DOM_DATA);return jstr(e,drive().view(elapsed()).glyph());
}

/** Spiegel fuer die Java-Huelle (Http, Diagnose, GuardService, EngineSound lesen weiter Car.*). */
FN(void, carState)(JNIEnv* e, jclass, jfloatArray fa, jlongArray la, jintArray ia, jbyteArray ver) {
    DomainScope ds(DOM_DATA);
    CarData d = car().snapshot();
    jfloat f[8] = {d.speed, d.rpm, d.volt, d.outTemp, d.fuel, d.steerDeg, d.speed16, d.mcuVolt};
    // v2.9: + lastDoor24 (Haube, Astra Tuerstatus) hinten angehaengt; Empfaenger mit 13/15 Eintraegen bekommen ihren Teil
    jlong l[16] = {d.odo, d.lastCan, d.lastGroup1, d.lastGroup2, d.lastGroup3, d.lastDoors, d.canFrames, d.lastSpeed16, d.lastSteer,
                   d.lastMcuVolt, d.lastMcu, d.glitchRejected, d.fastResp, d.lastDim, d.last24, d.lastDoor24};
    // v2.8: + kombiOff, Dimmer (0x14), 0x24 Byte 0, 41/01 Datenbytes 2..5 gueltig
    jint i[19] = {d.doors, d.belt, d.washer, d.handbrake, d.oilWarn, d.battWarn, d.body1Extra, d.swcKey, d.session,
                  d.mcuHandbrake, d.mcuReverse, d.mcuLight, d.mcuAcc, d.acSeen, d.radarSeen, d.kombiOff, d.dimmer, d.body24, d.body1Ok};
    if (fa && e->GetArrayLength(fa) >= 8) e->SetFloatArrayRegion(fa, 0, 8, f);
    if (la) { jsize n = e->GetArrayLength(la); if (n >= 13) e->SetLongArrayRegion(la, 0, n >= 16 ? 16 : n >= 15 ? 15 : 13, l); }
    if (ia) { jsize n = e->GetArrayLength(ia); if (n >= 15) e->SetIntArrayRegion(ia, 0, n >= 19 ? 19 : 15, i); }
    if (ver && e->GetArrayLength(ver) >= 48) e->SetByteArrayRegion(ver, 0, 48, (const jbyte*)d.canVersion);
}

// ------------------------------------------------------------------ Tempowarnung
FN(jint, limitSelect)(JNIEnv* e, jclass, jlong now, jlongArray la, jfloatArray fa) {
    DomainScope ds(DOM_DATA);
    LimitWarnC::Sel s = limitWarn().select(now);
    jlong l[4] = {s.at, s.ttl, s.distT0, s.distValid ? 1 : 0};
    jfloat f[2] = {s.v, s.distV0};
    e->SetLongArrayRegion(la, 0, 4, l);
    e->SetFloatArrayRegion(fa, 0, 2, f);
    return s.src;
}

FN(void, limitEvaluate)(JNIEnv* e, jclass, jlong now, jint src, jfloat v, jlong at, jlong ttl, jint limit, jint sign, jboolean usable,
                        jboolean held, jboolean zone, jlong generation, jlong usableUntil, jstring why, jint session) {
    DomainScope ds(DOM_DATA);
    LimitWarnC::Sel s{}; s.src = src; s.v = v; s.at = at; s.ttl = ttl;
    LimitSnap sn; sn.limit = limit; sn.sign = sign; sn.usable = usable; sn.held = held; sn.zone = zone; sn.generation = generation;
    sn.usableUntil = usableUntil; sn.why = str(e, why);
    limitWarn().evaluate(now, s, sn, session);
    Renderer::get().dataChanged();
}

/** i = {speed, limit, excess, warning, sign, held, zone, source}, l = {until}; Rueckgabe: Begruendung. */
FN(jstring, limitState)(JNIEnv* e, jclass, jlong now, jintArray ia, jlongArray la) {
    DomainScope ds(DOM_DATA);
    LimitState s = limitWarn().current(now);
    jint i[8] = {s.frame.speed, s.frame.limit, s.frame.excess, s.frame.warning, s.sign, s.signHeld, s.zone, s.source};
    jlong l[1] = {s.until};
    e->SetIntArrayRegion(ia, 0, 8, i);
    e->SetLongArrayRegion(la, 0, 1, l);
    return jstr(e, s.why);
}

FN(jstring, limitDescribe)(JNIEnv* e, jclass, jlong now) { DomainScope ds(DOM_DATA); return jstr(e, limitWarn().describe(now)); }

// ------------------------------------------------------------------ Drehmoment
FN(void, torqueParams)(JNIEnv* e, jclass, jfloatArray fa) {
    DomainScope ds(DOM_DATA);
    if (!fa || e->GetArrayLength(fa) < 11) return;
    float f[11]; e->GetFloatArrayRegion(fa, 0, 11, f);
    TorqueParams p;
    p.mass = f[0]; p.load = f[1]; p.cw = f[2]; p.area = f[3]; p.crr = f[4]; p.rdyn = f[5]; p.eta = f[6]; p.jEng = f[7]; p.jWheels = f[8];
    p.dragBase = f[9]; p.dragPerRpm = f[10];
    torque().setParams(p);
}

FN(void, torqueGps)(JNIEnv*, jclass, jlong t, jdouble alt, jfloat vAcc) { DomainScope ds(DOM_DATA); torque().onGps(t, alt, vAcc); }

/** f = {nm, kw, sigmaNm, accel, grade, rho, ratio, massNow}, l = {at, braking, gradeFromGps}; Rueckgabe: why. */
FN(jstring, torqueOut)(JNIEnv* e, jclass, jfloatArray fa, jlongArray la) {
    DomainScope ds(DOM_DATA);
    TorqueOut o = torque().out();
    jfloat f[8] = {o.nm, o.kw, o.sigmaNm, o.accel, o.grade, o.rho, o.ratio, o.massNow};
    jlong l[3] = {o.at, o.braking, o.gradeFromGps};
    e->SetFloatArrayRegion(fa, 0, 8, f);
    e->SetLongArrayRegion(la, 0, 3, l);
    return jstr(e, o.why);
}

// ------------------------------------------------------------------ FFT (Motorgeraeusch)
FN(jint, fftPeak)(JNIEnv* e, jclass, jshortArray buf, jint rate, jfloatArray out) {
    DomainScope ds(DOM_FFT);
    static FftC* f = nullptr;
    static std::vector<float> p;
    static std::vector<int16_t> x;
    jsize n = e->GetArrayLength(buf);
    if (n < 64 || (n & (n - 1))) return -1;
    if (!f || f->n != n) { delete f; f = new FftC(n); p.assign(n / 2, 0); x.assign(n, 0); }
    e->GetShortArrayRegion(buf, 0, n, (jshort*)x.data());
    int64_t t0 = nanoTime();
    f->power(x.data(), p.data());
    PeakResult r = analyzePeak(p.data(), n, rate);
    jfloat o[2] = {r.prominenceDb, (nanoTime() - t0) / 1000.f};
    e->SetFloatArrayRegion(out, 0, 2, o);
    return r.bin;
}

// ------------------------------------------------------------------ Renderer
/** Synchron (Astra-Blocker 3): true erst nach bestaetigter Freigabe; false = Render-Thread haengt -> Rueckfall. */
FN(jboolean, setSurface)(JNIEnv* e, jclass, jobject surface) {
    DomainScope ds(DOM_RENDER);
    ANativeWindow* w = surface ? ANativeWindow_fromSurface(e, surface) : nullptr;
    if (surface && !w) return JNI_FALSE;
    return Renderer::get().setWindow(w) ? JNI_TRUE : JNI_FALSE;
}

/** Wartet hoechstens timeoutMs auf das Ende der GL-Initialisierung: 1 bereit, 0 noch nicht, -1 gescheitert. */
FN(jint, renderWait)(JNIEnv*, jclass, jint timeoutMs) { DomainScope ds(DOM_RENDER); return Renderer::get().waitInit(timeoutMs); }

/** out = {Zustand (-1/0/1), Bilder auf dem aktuellen Fenster[, Stillstand ms (v2.6.2)]}; Rueckgabe: Grund bei Stoerung. */
FN(jstring, renderState)(JNIEnv* e, jclass, jlongArray out) {
    DomainScope ds(DOM_RENDER);
    RenderHealth h = Renderer::get().health();
    jlong o[3] = {h.state, h.winFrames, h.stallMs};
    jsize n = out ? e->GetArrayLength(out) : 0;
    if (n >= 2) e->SetLongArrayRegion(out, 0, n >= 3 ? 3 : 2, o);
    return jstr(e, h.why);
}

FN(void, setVisible)(JNIEnv*, jclass, jboolean v) { DomainScope ds(DOM_RENDER); Renderer::get().setVisible(v); }
FN(void, touch)(JNIEnv*, jclass, jint a, jfloat x, jfloat y) { DomainScope ds(DOM_RENDER); Renderer::get().touch(a, x, y); }
FN(void, touch2)(JNIEnv*, jclass, jint a, jfloat x0, jfloat y0, jfloat x1, jfloat y1) { DomainScope ds(DOM_RENDER); Renderer::get().touch2(a, x0, y0, x1, y1); }

FN(void, setPrefs)(JNIEnv* e, jclass, jstring spec) {
    DomainScope ds(DOM_RENDER);
    std::string s = str(e, spec);
    Renderer::get().post([s](Painter& p) { p.prefs = Prefs(); /* vollstaendiger Satz */ p.edit2(s); });
}

FN(void, setStatus)(JNIEnv*, jclass, jboolean sysNight, jboolean wifi, jboolean vpn, jboolean paused, jint sysTop) {
    DomainScope ds(DOM_RENDER);
    // v2.6.2: die GlDashView meldet jede Sekunde; ein Bild nur, wenn sich wirklich etwas geaendert hat
    Renderer::get().post([=](Painter& p) {
        bool redraw = p.host.sysNight != (bool)sysNight || p.host.wifi != (bool)wifi || p.host.vpn != (bool)vpn || p.host.paused != (bool)paused || p.host.sysTop != sysTop;
        p.host.sysNight = sysNight; p.host.wifi = wifi; p.host.vpn = vpn; p.host.paused = paused; p.host.sysTop = sysTop;
        if (redraw) Renderer::get().requestFrame();
    }, false);
}

/** v2.7: Android-Thermalstatus (PowerManager.THERMAL_STATUS_*, 0 = keine Angabe) fuer den Flow-Waechter. */
FN(void, setThermal)(JNIEnv*, jclass, jint status) {
    DomainScope ds(DOM_RENDER);
    Renderer::get().post([status](Painter&) {
        if (flowGovernor().thermal != status) { flowGovernor().thermal = status; Renderer::get().requestFrame(); }
    }, false);
}

/** v2.7: Flow-Zustand fuer /state und Diagnose (wartet hoechstens 300 ms auf den Render-Thread). */
FN(jstring, flowState)(JNIEnv* e, jclass) {
    DomainScope ds(DOM_RENDER);
    auto pr = std::make_shared<std::promise<std::string>>();
    auto fu = pr->get_future();
    Renderer::get().post([pr](Painter& p) {
        pr->set_value(flowDescribe(p.prefs.flow, p.prefs.flowCalm != 0, flowGovernor()) + " · Abzeichen " +
                      std::to_string(progressCount((uint32_t)p.prefs.garage)) + "/" + std::to_string(MS_COUNT));
    }, false);
    if (fu.wait_for(std::chrono::milliseconds(300)) != std::future_status::ready) return jstr(e, "Render-Thread beschaeftigt");
    return jstr(e, fu.get());
}

/** v2.15: kalibrierte Sensorprobe (TiltSensor, eigener Thread): Fahrzeugachsen m/s², src 1 Beschl., 2 Schwerkraft, 0 Rueckfall. */
FN(void, onTilt)(JNIEnv*, jclass, jlong tNs, jfloat r, jfloat f, jfloat u, jint src) {
    DomainScope ds(DOM_DATA);
    tiltInput().push((int64_t)tNs, r, f, u, src, elapsed());
}

FN(void, setVersion)(JNIEnv* e, jclass, jstring v) { DomainScope ds(DOM_RENDER); std::string s = str(e, v); Renderer::get().post([s](Painter& p) { p.host.version = s; }); }

FN(void, setToast)(JNIEnv* e, jclass, jstring text, jlong start) {
    DomainScope ds(DOM_RENDER);
    std::string s = str(e, text);
    Renderer::get().post([s, start](Painter& p) { p.host.toastText = s; p.host.toastStart = start; });
}

FN(void, setTargets)(JNIEnv* e, jclass, jobjectArray pkgs, jobjectArray labels) {
    DomainScope ds(DOM_RENDER);
    auto a = strs(e, pkgs), b = strs(e, labels);
    Renderer::get().post([a, b](Painter& p) {
        for (int i = 0; i < 3; i++) { p.host.target[i] = i < (int)a.size() ? a[i] : ""; p.host.targetLabel[i] = i < (int)b.size() ? b[i] : ""; }
    });
}

/** kind 0 = Diagnosezeilen, 1 = Einstellungen {Drehmoment, Modell, Stand}, ..., 8 = Was ist neu (v2.18). */
FN(void, setLines)(JNIEnv* e, jclass, jint kind, jobjectArray lines) {
    DomainScope ds(DOM_RENDER);
    auto l = strs(e, lines);
    Renderer::get().post([kind, l](Painter& p) {
        if (kind == 0) p.host.diag = l;
        else if (kind == 2) {          // v2.15 Meine Designs: "Name\x1fFamilie(0..2)\x1fFarbe an(0/1)\x1fFarbe ARGB"
            p.host.myDesigns.clear();
            p.host.myDesignsRev.clear();          // v2.11: Revision = Zeilen unveraendert (modifiziertes UTF-8 geht 1:1 zurueck)
            for (size_t i = 0; i < l.size(); i++) { if (i) p.host.myDesignsRev += '\n'; p.host.myDesignsRev += l[i]; }
            for (const std::string& r : l) {
                std::vector<std::string> f; size_t a = 0;
                for (;;) { size_t b = r.find('\x1f', a); f.push_back(r.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; }
                if (f.size() != 4 || p.host.myDesigns.size() >= (size_t)MY_DESIGNS_MAX) continue;   // neues Format separat validiert
                char* end = nullptr;
                long fam = strtol(f[1].c_str(), &end, 10);
                if (f[1].empty() || *end || fam < 0 || fam > 2) continue;
                MyDesign d; d.name = f[0];
                d.family = (int)fam; d.colorOn = f[2] == "1";
                d.color = (uint32_t)strtoll(f[3].c_str(), nullptr, 10) | 0xFF000000u;
                p.host.myDesigns.push_back(d);
            }
        } else if (kind == 5 || kind == 6 || kind == 7) {   // v2.15 Fahrtenbuch: Liste, Detail, Verlaufsfenster
            if (kind == 5) { p.host.tripList = l; p.host.tripListRev++; }
            else if (kind == 6) { p.host.tripDetail = l; p.host.tripDetailRev++; }
            else { p.host.tripWindow = l; p.host.tripWindowRev++; }
        } else if (kind == 4) {   // v2.13 Wetter: code, Regen mm/h, Schnee cm/h, Wolken %, Wind km/h, Windrichtung, Tag, Temp, Alter min, Status
            WeatherInfo w;
            auto fv = [&l](size_t i) { return i < l.size() && !l[i].empty() ? (float)strtod(l[i].c_str(), nullptr) : NAN; };
            if (l.size() >= 10 && !l[0].empty()) {
                w.code = atoi(l[0].c_str()); w.valid = w.code >= 0;
                w.rain = std::isnan(fv(1)) ? 0 : fv(1); w.snow = std::isnan(fv(2)) ? 0 : fv(2); w.cloud = std::isnan(fv(3)) ? 0 : fv(3);
                w.wind = std::isnan(fv(4)) ? 0 : fv(4); w.windDir = std::isnan(fv(5)) ? 0 : fv(5); w.day = l[6] != "0"; w.temp = fv(7);
                w.ageMin = atoi(l[8].c_str());
            }
            p.host.wx = w;
            p.host.setWeather = l.size() >= 10 ? l[9] : "";
        } else if (kind == 8) {   // v2.18 Was ist neu: "# name | code", dann "@ name | code | JJJJ-MM-TT | Titel" / "- Punkt"
            p.host.changelog = l; p.host.changelogRev++;
        } else if (kind == 3) {
            for (int i = 0; i < 5; i++) p.host.styleNames[i] = i < (int)l.size() ? l[i] : "";
        } else { p.host.setTorque = l.size() > 0 ? l[0] : ""; p.host.setModel = l.size() > 1 ? l[1] : ""; p.host.setStand = l.size() > 2 ? l[2] : "";
               p.host.setDim = l.size() > 3 ? l[3] : "";
               p.host.tripRecording = !l.empty() && l.back() == "rec=1"; }
    }, kind == 8 ? Renderer::get().mode() == Painter::VERSIONS
       : kind == 4 ? (Renderer::get().mode() == Painter::HOME || Renderer::get().mode() == Painter::SETTINGS)
       : kind >= 5 && kind <= 7 ? (Renderer::get().mode() == Painter::TRIPS || Renderer::get().mode() == Painter::TRIP ||
                                   (kind == 5 && Renderer::get().mode() == Painter::SETTINGS))
       : kind == 0 ? Renderer::get().mode() == Painter::DIAG
       : kind == 1 ? Renderer::get().mode() == Painter::SETTINGS
                   : Renderer::get().mode() == Painter::MYDESIGNS || Renderer::get().mode() == Painter::DESIGNS || Renderer::get().mode() == Painter::THEME);
}

// ------------------------------------------------------------------ v2.19 Streckenkarte
/** Archivpositionen der geoeffneten Fahrt (TripBridge-Worker): Paket hier bauen, nie im Zeichenpfad. Keine Positionen im Log. */
FN(void, tripGeo)(JNIEnv* e, jclass, jint req, jstring jid, jint flags, jlong durMs, jdouble totalKm, jintArray jms, jdoubleArray jlat,
                  jdoubleArray jlon, jfloatArray jkmh, jfloatArray jcrs, jbyteArray jfl) {
    DomainScope ds(DOM_DATA);
    std::string id = str(e, jid);
    jsize n = jms ? e->GetArrayLength(jms) : 0;
    auto len = [e](jarray a) { return a ? e->GetArrayLength(a) : 0; };
    if (len(jlat) < n || len(jlon) < n || len(jkmh) < n || len(jcrs) < n || len(jfl) < n) n = 0;
    std::vector<GeoIn> in((size_t)std::max<jsize>(0, n));
    if (n > 0) {
        std::vector<jint> ms(n); std::vector<jdouble> la(n), lo(n); std::vector<jfloat> v(n), c(n); std::vector<jbyte> f(n);
        e->GetIntArrayRegion(jms, 0, n, ms.data()); e->GetDoubleArrayRegion(jlat, 0, n, la.data()); e->GetDoubleArrayRegion(jlon, 0, n, lo.data());
        e->GetFloatArrayRegion(jkmh, 0, n, v.data()); e->GetFloatArrayRegion(jcrs, 0, n, c.data()); e->GetByteArrayRegion(jfl, 0, n, f.data());
        for (jsize i = 0; i < n; i++) in[i] = GeoIn{ms[i], la[i], lo[i], v[i], c[i], -1.f, (uint8_t)f[i]};
    }
    auto g = TripLive::get().open(req, id, flags, durMs, totalKm, std::move(in));
    std::shared_ptr<const TripGeo> cg = g;
    Renderer::get().post([cg](Painter& p) { p.tripGeoIn(cg); }, Renderer::get().mode() == Painter::TRIP);
}

/** 1 Hz aus Fahrdaten (nur bei Aufzeichnung mit GPS): Messung der laufenden Fahrt in den RAM-Ring; lat NaN = kein frischer Fix.
 *  fixAgeMs = Alter des Fixes (< 0 = keiner). Neues Paket nur, wenn genau diese Fahrt im Fahrtenbuch offen ist. */
FN(void, tripFix)(JNIEnv* e, jclass, jstring jid, jint relMs, jdouble lat, jdouble lon, jfloat kmh, jfloat course, jfloat acc, jlong fixAgeMs,
                  jboolean gpsOn) {
    DomainScope ds(DOM_DATA);
    GeoIn f{relMs, lat, lon, kmh, course, acc, 0};
    int64_t at = fixAgeMs >= 0 && std::isfinite(lat) ? uptime() - fixAgeMs : 0;
    // Fahrtseite nicht offen (Cockpit, andere Seiten): nur in den RAM-Ring, kein Neuaufbau, kein Bild (keine Mehrarbeit).
    // K2: Fahrtseite offen, aber Karte verdeckt (App im Hintergrund, Anzeige aus, anderer Reiter, Quellenansicht): Punkt nur
    // anhaengen; das naechste Paket bei sichtbarer Karte enthaelt alles.
    TripLive& L = TripLive::get();
    const bool page = Renderer::get().mode() == Painter::TRIP;
    if (!page) L.close();
    auto g = L.fix(str(e, jid), f, at, gpsOn, page && Renderer::get().shown() && L.isShown());
    if (!g) return;
    std::shared_ptr<const TripGeo> cg = g;
    Renderer::get().post([cg](Painter& p) { p.tripGeoIn(cg); }, true);
}

/** Vorhandener Offline-Index (root leer = keiner); stamp/datenstand aus meta.txt. Lesend, kein Netz. */
FN(void, mapIndex)(JNIEnv* e, jclass, jstring root, jlong stamp, jstring stand) {
    DomainScope ds(DOM_DATA);
    MapService& m = MapService::get();
    m.setOnReady([] { Renderer::get().post([](Painter&) {}, Renderer::get().mode() == Painter::TRIP); });

    m.setIndex(str(e, root), stamp, str(e, stand));
}

/** Icons: je App size*size ARGB in icons (hat[i] = false -> kein Icon). */
FN(void, setApps)(JNIEnv* e, jclass, jobjectArray labels, jobjectArray keys, jobjectArray pkgs, jintArray icons, jbooleanArray has, jint size) {
    DomainScope ds(DOM_RENDER);
    auto L = strs(e, labels), K = strs(e, keys), P = strs(e, pkgs);
    auto list = std::make_shared<std::vector<AppEntry>>();
    jsize n = (jsize)std::min(L.size(), std::min(K.size(), P.size()));
    std::vector<jboolean> h(n, JNI_FALSE);
    if (has && e->GetArrayLength(has) >= n) e->GetBooleanArrayRegion(has, 0, n, h.data());
    jsize total = icons ? e->GetArrayLength(icons) : 0;
    for (jsize i = 0; i < n; i++) {
        AppEntry a; a.label = L[i]; a.key = K[i]; a.pkg = P[i];
        if (h[i] && size > 0 && (jsize)((i + 1) * size * size) <= total) {
            a.iconW = a.iconH = size;
            a.iconArgb = std::make_shared<std::vector<uint32_t>>((size_t)size * size);
            e->GetIntArrayRegion(icons, i * size * size, size * size, (jint*)a.iconArgb->data());
        }
        list->push_back(std::move(a));
    }
    Renderer::get().post([list](Painter& p) { p.host.apps = list; p.host.appsGen++; });
}

FN(void, setFont)(JNIEnv* e, jclass, jint id, jbyteArray data) {
    DomainScope ds(DOM_RENDER);
    if (!data) return;
    jsize n = e->GetArrayLength(data);
    auto v = std::make_shared<std::vector<uint8_t>>((size_t)n);
    e->GetByteArrayRegion(data, 0, n, (jbyte*)v->data());
    Renderer::get().post([id, v](Painter& p) { p.fonts().setEmbedded(id, std::move(*v)); });
}

/** v2.9: Bildmaterial (id 0 = Maxim-Strecke): genau w*h ARGB kopieren, JNI-Zugriff sofort beenden, Textur erst im GL-Kontext. */
FN(void, setImage)(JNIEnv* e, jclass, jint id, jintArray px, jint w, jint h) {
    DomainScope ds(DOM_RENDER);
    if (id != 0 || !px || w <= 0 || h <= 0 || w > 2048 || h > 2048 || e->GetArrayLength(px) != w * h) return;
    auto v = std::make_shared<std::vector<uint32_t>>((size_t)w * h);
    e->GetIntArrayRegion(px, 0, w * h, (jint*)v->data());
    Renderer::get().post([v, w, h](Painter& p) { p.fonts().setCircuit(v, w, h); });
}

FN(jboolean, back)(JNIEnv*, jclass) { DomainScope ds(DOM_RENDER); return Renderer::get().back(); }
FN(void, goHome)(JNIEnv*, jclass) { DomainScope ds(DOM_RENDER); Renderer::get().goHome(); }
FN(jint, mode)(JNIEnv*, jclass) { return Renderer::get().mode(); }
FN(void, openPage)(JNIEnv*, jclass, jint mode, jint slot) {
    DomainScope ds(DOM_RENDER);
    Renderer::get().post([mode, slot](Painter& p) { p.mode = mode; p.page = 0; if (mode == Painter::PICK) p.pickSlot = slot; });
}

FN(jbyteArray, offscreen)(JNIEnv* e, jclass, jint w, jint h, jint theme, jint mode, jint limit) {
    DomainScope ds(DOM_RENDER);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return nullptr;
    std::vector<uint8_t> px = Renderer::get().offscreen(w, h, theme, mode, limit, 5000);
    if (px.empty()) return nullptr;
    jbyteArray a = e->NewByteArray((jsize)px.size());
    if (a) e->SetByteArrayRegion(a, 0, (jsize)px.size(), (const jbyte*)px.data());
    return a;
}

/** out = {workP50, workP95, workP99, workMax, gapP50, gapP95, missedPct, fps, frames, missed, timed, msaa[, skipped (v2.15)[, Display-Hz, Teiler, gemessener Verzug ms oder -1, Wechsel auf halben Takt (2.22.5)]]}; Rueckgabe: GL-Name. */
FN(jstring, frameStats)(JNIEnv* e, jclass, jfloatArray out) {
    DomainScope ds(DOM_RENDER);
    FrameStats s = Renderer::get().stats();
    jfloat o[12] = {s.workP50, s.workP95, s.workP99, s.workMax, s.gapP50, s.gapP95, s.missedPct, s.fps, (float)s.frames, (float)s.missed, (float)s.timed, (float)s.msaa};
    if (out && e->GetArrayLength(out) >= 12) e->SetFloatArrayRegion(out, 0, 12, o);
    if (out && e->GetArrayLength(out) >= 13) { jfloat sk = (float)s.skipped; e->SetFloatArrayRegion(out, 12, 1, &sk); }
    if (out && e->GetArrayLength(out) >= 17) { jfloat b[4] = {s.hz, (float)s.teiler, s.verzugGemessen ? s.verzugMs : -1.f, (float)s.halbe}; e->SetFloatArrayRegion(out, 13, 4, b); }   // 2.22.5
    return jstr(e, s.gl);
}

// 3D-Fahrt (2.21): transport is called exclusively by P2's loader thread.
#include "strassen.h"
#include "welt3d_app.h"
#include "messung.h"
namespace {
jobject fahrtBridge = nullptr;
jmethodID fahrtAsset = nullptr, fahrtGet = nullptr;
struct FahrtEnv {
    JNIEnv* e=nullptr; bool attached=false;
    FahrtEnv() { if (g_vm && g_vm->GetEnv((void**)&e,JNI_VERSION_1_6)!=JNI_OK) {
#ifdef __ANDROID__
        attached=g_vm->AttachCurrentThread(&e,nullptr)==JNI_OK;
#else
        attached=g_vm->AttachCurrentThread((void**)&e,nullptr)==JNI_OK;
#endif
    }}
    ~FahrtEnv(){if(attached)g_vm->DetachCurrentThread();}
};
std::vector<uint8_t> fahrtCall(jmethodID method,const std::string& name) {
    FahrtEnv env; if(!env.e||!fahrtBridge||!method)return {};
    JNIEnv* e=env.e; jstring n=e->NewStringUTF(name.c_str());
    auto b=(jbyteArray)e->CallObjectMethod(fahrtBridge,method,n);e->DeleteLocalRef(n);
    if(e->ExceptionCheck()){e->ExceptionClear();if(b)e->DeleteLocalRef(b);return {};}
    std::vector<uint8_t> data;
    if(b){jsize size=e->GetArrayLength(b);if(size>=0&&size<=16*1024*1024+12){data.resize(size);e->GetByteArrayRegion(b,0,size,(jbyte*)data.data());}e->DeleteLocalRef(b);}
    if(e->ExceptionCheck()){e->ExceptionClear();data.clear();}return data;
}
}
FN(void, fahrtInit)(JNIEnv* e,jclass,jstring cache,jobject bridge){
    if(fahrtBridge||!bridge)return;
    jclass c=e->GetObjectClass(bridge);
    fahrtAsset=e->GetMethodID(c,"asset","(Ljava/lang/String;)[B");
    fahrtGet=e->GetMethodID(c,"get","(Ljava/lang/String;)[B");e->DeleteLocalRef(c);
    if(e->ExceptionCheck()){e->ExceptionClear();return;}
    fahrtBridge=e->NewGlobalRef(bridge);
    // 2.22: neue Kachel der Draufsicht -> Karte in HOME/Vollbild einmal neu zeichnen
    TopService::get().setOnReady([] { int md = Renderer::get().mode(); Renderer::get().post([](Painter&) {}, md == Painter::HOME || md == Painter::MAP); });
    StrassenDienst::get().setOnReady([] { int md = Renderer::get().mode(); Renderer::get().post([](Painter&) {}, md == Painter::HOME || md == Painter::MAP); });   // 2.22.2: Strassen fuer die Ortung geladen
    welt3d_app::einrichten(str(e,cache),[](const std::string& name,std::vector<uint8_t>& b){b=fahrtCall(fahrtAsset,name);return !b.empty();},
        [](const std::string& url,std::vector<uint8_t>& b,uint64_t& bytes){auto r=fahrtCall(fahrtGet,url);if(r.size()<12)return -1;
            uint32_t status=0;bytes=0;for(int i=0;i<4;i++)status|=uint32_t(r[i])<<(8*i);for(int i=0;i<8;i++)bytes|=uint64_t(r[i+4])<<(8*i);
            b.assign(r.begin()+12,r.end());return int32_t(status);});
}
FN(void, fahrtEnabled)(JNIEnv*,jclass,jboolean an){welt3d_app::aktiviert(an);Renderer::get().dataChanged();}
// 2.22.1: Auch die Karte ruft ab (eigene Erlaubnis, siehe welt3d_app.h); der Java-Transport dient beiden.
FN(jboolean, fahrtNetAllowed)(JNIEnv*,jclass){return welt3d_app::netz_erlaubt()||welt3d_app::karte_netz_erlaubt();}
FN(void, fahrtDevice)(JNIEnv*,jclass,jfloat t,jfloat b,jint i,jint v,jint f,jint fm,jint thermal){messung::geraet(t,b,i,v,f,fm);messung::thermal_status(thermal);if(welt3d_app::waerme_wechsel(t))Renderer::get().dataChanged();}
FN(jstring, fahrtFinish)(JNIEnv* e,jclass){return jstr(e,messung::abschluss("2.22.3"));}
// 2.22.1 (H2): Die Waermepause steht nicht mehr im Fenster; hier (Einstellungen, 3D-Fahrt und Messung) wird sie benannt.
FN(jstring, fahrtSummary)(JNIEnv* e,jclass){
    std::string s=messung::anzeige();
    if(welt3d::waermepause())s="3D-Fahrt: W\xC3\xA4rmepause, das Ger\xC3\xA4t ist warm. Das Fenster zeigt solange die Karte von oben.\n"+s;
    return jstr(e,s);
}
