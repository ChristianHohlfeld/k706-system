// Strang e link placeholder. Delete when merging strand d's strong welt3d.cpp.
#include "welt3d.h"
namespace welt3d {
__attribute__((weak)) Bild bild(int,bool,int,int){return {};}
__attribute__((weak)) bool bewegt(){return false;}
__attribute__((weak)) const char* grund(){return "Keine 3D-Kartendaten";}
__attribute__((weak)) const char* quellen(){return "";}
__attribute__((weak)) void gl_verloren(){}
__attribute__((weak)) void pause(bool){}
}
