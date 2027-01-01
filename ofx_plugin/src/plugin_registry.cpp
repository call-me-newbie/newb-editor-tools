#include "ofxCore.h"

#if defined(_WIN32) || defined(_WIN64)
  #define OFX_EXPORT_API __declspec(dllexport)
#else
  #define OFX_EXPORT_API __attribute__((visibility("default")))
#endif

OfxPlugin* getDeflickerPlugin();
OfxPlugin* getOutlineFillPlugin();

extern "C" {

OFX_EXPORT_API int OfxGetNumberOfPlugins(void) {
    return 2;
}

OFX_EXPORT_API OfxPlugin* OfxGetPlugin(int nth) {
    if (nth == 0) return getDeflickerPlugin();
    if (nth == 1) return getOutlineFillPlugin();
    return nullptr;
}

} // extern "C"
