#include <AppVersion.h>

#include "InkMuxBuild.h"

// Only this translation unit receives the changing version and Git defines.
#ifndef CROSSINK_VERSION
#define CROSSINK_VERSION "dev"
#endif

#ifndef CROSSINK_GIT_SHA
#define CROSSINK_GIT_SHA "unknown"
#endif

#ifndef CROSSINK_GIT_DIRTY
#define CROSSINK_GIT_DIRTY "unknown"
#endif

#ifndef CROSSINK_SUPPORT_VERSION
#define CROSSINK_SUPPORT_VERSION "unknown"
#endif
#ifndef CROSSINK_SDK_SHA
#define CROSSINK_SDK_SHA "unknown"
#endif

namespace AppVersion {
const char* version() { return CROSSINK_VERSION; }
// The T5 and Metalio 4 Plus builds are InkMux (or InkMux Prime, src/InkMuxBuild.h), versioned separately from
// CrossInk (2.1.0.N).
#if defined(INKMUX_PRIME) && INKMUX_PRIME
const char* versionLabel() { return "InkMux Prime " CROSSINK_VERSION; }
#elif INKMUX_DEVICE
const char* versionLabel() { return "InkMux " CROSSINK_VERSION; }
#else
const char* versionLabel() { return "CrossInk " CROSSINK_VERSION; }
#endif
const char* userAgent() { return "CrossInk-ESP32-" CROSSINK_VERSION; }
const char* supportVersion() { return CROSSINK_SUPPORT_VERSION; }
const char* sdkSha() { return CROSSINK_SDK_SHA; }
const char* gitSha() { return CROSSINK_GIT_SHA; }
const char* gitDirtyFlag() { return CROSSINK_GIT_DIRTY; }
}  // namespace AppVersion
