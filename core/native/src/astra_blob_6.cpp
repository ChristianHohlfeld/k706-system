#include "astra_assets.h"
namespace k706 {
extern const char astraData6_0[];
extern const char astraData6_1[];
extern const char astraData6_2[];
extern const char astraData6_3[];
extern const char astraData6_4[];
extern const char astraData6_5[];
extern const char astraData6_6[];
static const char* const chunks[] = {astraData6_0,astraData6_1,astraData6_2,astraData6_3,astraData6_4,astraData6_5,astraData6_6};
const AstraBlob& astraBlob6() { static const AstraBlob b{2048,476,chunks,7}; return b; }
}
