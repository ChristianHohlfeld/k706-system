// Host-Ersatz (nur Tests): auf dem Host gibt es kein Fenster, der Renderer arbeitet mit pbuffer/offscreen.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ANativeWindow ANativeWindow;
void ANativeWindow_release(ANativeWindow* w);
int32_t ANativeWindow_setBuffersGeometry(ANativeWindow* w, int32_t width, int32_t height, int32_t format);
#ifdef __cplusplus
}
#endif
