// Host-Ersatz (nur Tests) fuer <android/choreographer.h>: 60-Hz-Takt im Host-Looper.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct AChoreographer AChoreographer;
typedef void (*AChoreographer_frameCallback)(long frameTimeNanos, void* data);
AChoreographer* AChoreographer_getInstance(void);
void AChoreographer_postFrameCallback(AChoreographer* c, AChoreographer_frameCallback cb, void* data);
void AChoreographer_postFrameCallbackDelayed(AChoreographer* c, AChoreographer_frameCallback cb, void* data, long delayMillis);
#ifdef __cplusplus
}
#endif
