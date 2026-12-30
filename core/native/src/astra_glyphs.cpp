#include "astra_assets.h"
namespace k706 {
extern const AstraGlyph glyph0[];
extern const AstraKern kern0[];
extern const AstraGlyph glyph1[];
extern const AstraKern kern1[];
extern const AstraGlyph glyph2[];
extern const AstraKern kern2[];
const AstraAtlas& astraAtlas(int fam) { static const AstraAtlas a[] = {
{6,2048,632,glyph0,574,kern0,9282,{1583,469,128,128},{{1714,469,160,160},{1877,469,160,160}}},
{7,2048,616,glyph1,574,kern1,9444,{1786,323,128,128},{{0,454,160,160},{163,454,160,160}}},
{8,2048,604,glyph2,574,kern2,9522,{0,443,128,128},{{131,443,160,160},{294,443,160,160}}},
}; return a[fam>=0 && fam<3 ? fam:0]; }
}
