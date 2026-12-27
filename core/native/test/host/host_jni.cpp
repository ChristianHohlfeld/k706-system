// Host-Testhaken als JNI (Klasse local.k706.guard.NativeTestHooks, nur Host-libk706, nie im APK).
#include <jni.h>
#include <cstring>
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
}
HK(void, newWindow)(JNIEnv*, jclass, jint w, jint h) { hosttest::newWindow(w, h); }
HK(void, destroyWindow)(JNIEnv*, jclass) { hosttest::destroyWindow(); }
HK(jlong, violations)(JNIEnv*, jclass) { return hosttest::violations(); }
HK(jlong, openRefs)(JNIEnv*, jclass) { return hosttest::openRefs(); }
HK(jlong, swaps)(JNIEnv*, jclass) { return hosttest::swaps(); }
HK(jlong, wakes)(JNIEnv*, jclass) { return (jlong)k706::Renderer::get().wakeCount(); }
HK(jint, scratchAllocs)(JNIEnv*, jclass) { return k706::Renderer::get().scratchAllocs(); }
HK(jint, inSwap)(JNIEnv*, jclass) { return hosttest::faults().inSwap.load(); }
