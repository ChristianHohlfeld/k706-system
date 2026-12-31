#include "astra_assets.h"
namespace k706 {
extern const AstraGlyph glyph0[];
extern const AstraKern kern0[];
extern const AstraGlyph glyph1[];
extern const AstraKern kern1[];
extern const AstraGlyph glyph2[];
extern const AstraKern kern2[];
const AstraAtlas& astraAtlas(int fam) { static const AstraAtlas a[] = {
{6,2048,476,glyph0,595,kern0,0,{1223,315,128,128},{{1354,315,160,160},{1517,315,160,160}}},
{7,2048,600,glyph1,595,kern1,0,{1663,275,128,128},{{1794,275,160,160},{0,438,160,160}}},
{8,2048,568,glyph2,595,kern2,0,{1812,275,128,128},{{0,406,160,160},{163,406,160,160}}},
}; return a[fam>=0 && fam<3 ? fam:0]; }
}
