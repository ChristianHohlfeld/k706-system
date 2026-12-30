#include "astra_assets.h"
namespace k706 {
extern const char astraData6_0[];
extern const char astraData6_1[];
extern const char astraData6_2[];
extern const char astraData6_3[];
extern const char astraData6_4[];
extern const char astraData6_5[];
extern const char astraData6_6[];
extern const char astraData6_7[];
static const char* const chunks[] = {astraData6_0,astraData6_1,astraData6_2,astraData6_3,astraData6_4,astraData6_5,astraData6_6,astraData6_7};
const AstraBlob& astraBlob6() { static const AstraBlob b{2048,632,chunks,8}; return b; }
}
