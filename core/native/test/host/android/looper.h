// Host-Ersatz (nur Tests) fuer <android/looper.h>: minimaler ALooper auf poll().
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ALooper ALooper;
typedef int (*ALooper_callbackFunc)(int fd, int events, void* data);
enum { ALOOPER_EVENT_INPUT = 1, ALOOPER_EVENT_OUTPUT = 2, ALOOPER_EVENT_ERROR = 4, ALOOPER_EVENT_HANGUP = 8 };
ALooper* ALooper_prepare(int opts);
int ALooper_addFd(ALooper* l, int fd, int ident, int events, ALooper_callbackFunc cb, void* data);
int ALooper_pollOnce(int timeoutMillis, int* outFd, int* outEvents, void** outData);
#ifdef __cplusplus
}
#endif
