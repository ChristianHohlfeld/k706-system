// VW-Emblem (Port von VwEmblem.java, Astra v2.5.12): flaches, monochromes Abzeichen, Viewbox 100.
#pragma once
#include "gfx.h"
namespace k706 {
const Path& emblemPath();
void drawEmblem(Canvas& c, float cx, float cy, float size, uint32_t rgb, float alpha);
void drawEmblemHeader(Canvas& c, bool night, float visibility);
}
