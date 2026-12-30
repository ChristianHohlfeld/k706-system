#pragma once
#include "gfx.h"
namespace k706 {
struct AstraBlob { int w,h; const char* const* chunks; int count; };
struct AstraRect { float x,y,w,h; };
struct AstraGlyph { int role,cp,x,y,w,h; float left,top,advance,tracking; };
struct AstraKern { int role,a,b; float value; };
struct AstraAtlas { int blob,w,h; const AstraGlyph* glyph; int count; const AstraKern* kern; int kernCount; AstraRect park,arrow[2]; };
const AstraAtlas& astraAtlas(int fam);
const AstraBlob& astraBlob(int id);
TexRef astraTexture(Gfx& g,int id);
}
