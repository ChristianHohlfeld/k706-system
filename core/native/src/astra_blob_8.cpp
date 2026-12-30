#include "astra_assets.h"
namespace k706 {
extern const char astraData8_0[];
extern const char astraData8_1[];
extern const char astraData8_2[];
extern const char astraData8_3[];
extern const char astraData8_4[];
extern const char astraData8_5[];
static const char* const chunks[] = {astraData8_0,astraData8_1,astraData8_2,astraData8_3,astraData8_4,astraData8_5};
const AstraBlob& astraBlob8() { static const AstraBlob b{2048,604,chunks,6}; return b; }
}
