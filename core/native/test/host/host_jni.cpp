// Host-Testhaken als JNI (Klasse local.k706.guard.NativeTestHooks, nur Host-libk706, nie im APK).
#include <jni.h>
#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <string>
#include "../../src/renderer.h"
#include "host_hooks.h"

#define HK(ret, name) extern "C" JNIEXPORT ret JNICALL Java_local_k706_guard_NativeTestHooks_##name

HK(void, fault)(JNIEnv* e, jclass, jstring name, jint v) {
    const char* c = e->GetStringUTFChars(name, nullptr);
    std::string n = c; e->ReleaseStringUTFChars(name, c);
    hosttest::Faults& f = hosttest::faults();
    if (n == "ctxFail") f.ctxFail = v;
    else if (n == "ctxDelayMs") f.ctxDelayMs = v;
    else if (n == "swapFail") f.swapFail = v;
    else if (n == "swapDelayMs") f.swapDelayMs = v;
    else if (n == "swapDelayOnce") f.swapDelayOnce = v;
    else if (n == "noVsync") f.noVsync = v;
    else if (n == "queryHangOnce") f.queryHangOnce = v;
    else if (n == "kachelGpu") f.kachelGpu = v;
    else if (n == "fboFailNth") f.fboFailNth = v;
}
HK(void, newWindow)(JNIEnv*, jclass, jint w, jint h) { hosttest::newWindow(w, h); }
HK(void, destroyWindow)(JNIEnv*, jclass) { hosttest::destroyWindow(); }
HK(jlong, violations)(JNIEnv*, jclass) { return hosttest::violations(); }
HK(jlong, openRefs)(JNIEnv*, jclass) { return hosttest::openRefs(); }
HK(jlong, swaps)(JNIEnv*, jclass) { return hosttest::swaps(); }
HK(jlong, kachelBilder)(JNIEnv*, jclass) { return hosttest::kachelBilder(); }
HK(jlong, kachelFalsch)(JNIEnv*, jclass) { return hosttest::kachelFalsch(); }
HK(jlong, wakes)(JNIEnv*, jclass) { return (jlong)k706::Renderer::get().wakeCount(); }
HK(jint, scratchAllocs)(JNIEnv*, jclass) { return k706::Renderer::get().scratchAllocs(); }
HK(jint, inSwap)(JNIEnv*, jclass) { return hosttest::faults().inSwap.load(); }
/**
 * v2.6.2: Gfx::makeTarget(w, h, samples) im Render-Thread. Rueckgabe: Bit 0 = Ziel erhalten, Bits 1..7 = Zahl der
 * FBO-Pruefungen dieses Aufrufs, Bit 8 = fboError gesetzt; -1 = Render-Thread antwortet nicht.
 */
HK(jint, fboProbe)(JNIEnv*, jclass, jint w, jint h, jint samples) {
    auto pr = std::make_shared<std::promise<int>>();
    auto fu = pr->get_future();
    k706::Renderer::get().post([pr, w, h, samples](k706::Painter&) {
        k706::Gfx* g = k706::Renderer::get().gfx();
        if (!g) { pr->set_value(-1); return; }
        g->fboError.clear();
        int c0 = hosttest::faults().fboChecks.load();
        k706::TexRef t = g->makeTarget(w, h, samples);
        int checks = hosttest::faults().fboChecks.load() - c0;
        int r = (t ? 1 : 0) | ((checks & 127) << 1) | (g->fboError.empty() ? 0 : 256);
        g->fboError.clear();
        pr->set_value(r);
    }, false);
    if (fu.wait_for(std::chrono::seconds(3)) != std::future_status::ready) return -1;
    return fu.get();
}
HK(jint, maxSamples)(JNIEnv*, jclass) { k706::Gfx* g = k706::Renderer::get().gfx(); return g ? g->maxSamples : -1; }
