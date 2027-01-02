package local.k706.guard;

/** v2.6.1 Host-Testhaken der Host-libk706 (core/native/test/host/host_jni.cpp) – nur Tests, nie im APK. */
final class NativeTestHooks {
    private NativeTestHooks() {}
    static native void fault(String name, int v);
    static native void newWindow(int w, int h);
    static native void destroyWindow();
    static native long violations();
    static native long openRefs();
    static native long swaps();
    static native long wakes();
    static native long kachelBilder();
    static native long kachelFalsch();
    static native int scratchAllocs();
    static native int inSwap();
    // v2.6.2
    static native int fboProbe(int w, int h, int samples);
    static native int maxSamples();
}
