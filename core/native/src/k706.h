// K706 nativer Kern (v2.6): gemeinsame Hilfen. Zeitbasen wie Android:
//   elapsed() = SystemClock.elapsedRealtime (CLOCK_BOOTTIME), uptime() = uptimeMillis (CLOCK_MONOTONIC),
//   wallMs()  = System.currentTimeMillis.
#pragma once
#include <cstdint>
#include <cmath>
#include <ctime>

namespace k706 {

inline int64_t clockMs(clockid_t id) {
    timespec ts; clock_gettime(id, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#ifdef CLOCK_BOOTTIME
inline int64_t elapsed() { return clockMs(CLOCK_BOOTTIME); }
#else
inline int64_t elapsed() { return clockMs(CLOCK_MONOTONIC); }
#endif
inline int64_t uptime() { return clockMs(CLOCK_MONOTONIC); }
inline int64_t wallMs() { return clockMs(CLOCK_REALTIME); }
inline int64_t nanoTime() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec; }

/** Java Math.round(float): floor(x + 0.5) mit int-Saettigung. */
inline int jround(float x) {
    if (std::isnan(x)) return 0;
    double r = std::floor((double)x + 0.5);
    if (r >= 2147483647.0) return 2147483647;
    if (r <= -2147483648.0) return (int)-2147483647 - 1;
    return (int)r;
}
inline int64_t jroundl(double x) { return (int64_t)std::floor(x + 0.5); }
template <class T> inline T clampv(T v, T a, T b) { return v < a ? a : v > b ? b : v; }
static const int MISSING = (int)0x80000000;   // Integer.MIN_VALUE

}  // namespace k706

#if defined(__ANDROID__)
#include <android/log.h>
#define KLOGI(...) __android_log_print(ANDROID_LOG_INFO, "K706Native", __VA_ARGS__)
#define KLOGW(...) __android_log_print(ANDROID_LOG_WARN, "K706Native", __VA_ARGS__)
#else
#include <cstdio>
#define KLOGI(...) do { std::fprintf(stderr, "I/K706Native: " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#define KLOGW(...) do { std::fprintf(stderr, "W/K706Native: " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#endif
