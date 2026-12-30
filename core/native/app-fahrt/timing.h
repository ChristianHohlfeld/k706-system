#pragma once
#include <cmath>
namespace fahrt_gl {
// An elapsed GPU interval cannot exceed the wall time since submitting its begin.
// Two milliseconds tolerate the timestamp clocks' resolution; never synchronise GL.
inline bool query_plausible(double gpu_ms,double wall_ms) {
    return std::isfinite(gpu_ms)&&std::isfinite(wall_ms)&&gpu_ms>=0&&wall_ms>=0&&gpu_ms<=wall_ms+2;
}
}
