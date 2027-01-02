#include "ofxCore.h"

#if defined(_WIN32) || defined(_WIN64)
  #define OFX_EXPORT_API __declspec(dllexport)
#else
  #define OFX_EXPORT_API __attribute__((visibility("default")))
#endif

OfxPlugin* getDeflickerPlugin();
OfxPlugin* getOutlineFillPlugin();
OfxPlugin* getShowcasePlugin();
OfxPlugin* getCallToActionPlugin();

extern "C" {

OFX_EXPORT_API int OfxGetNumberOfPlugins(void) {
    return 4;
}

OFX_EXPORT_API OfxPlugin* OfxGetPlugin(int nth) {
    if (nth == 0) return getDeflickerPlugin();
    if (nth == 1) return getOutlineFillPlugin();
    if (nth == 2) return getShowcasePlugin();
    if (nth == 3) return getCallToActionPlugin();
    return nullptr;
}

} // extern "C"
