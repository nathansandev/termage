#ifndef TERMAGE_VERSION_H
#define TERMAGE_VERSION_H

#if defined(__has_include)
#if __has_include("termage_version_generated.h")
#include "termage_version_generated.h"
#define TERMAGE_VERSION_RESOLVED 1
#endif
#endif

#ifndef TERMAGE_VERSION_RESOLVED
#ifndef TERMAGE_VERSION_MAJOR
#define TERMAGE_VERSION_MAJOR 0
#endif
#ifndef TERMAGE_VERSION_MINOR
#define TERMAGE_VERSION_MINOR 0
#endif
#ifndef TERMAGE_VERSION_PATCH
#define TERMAGE_VERSION_PATCH 0
#endif
#ifndef TERMAGE_VERSION_STRING
#define TERMAGE_VERSION_STRING "0.0.0-dev"
#endif
#endif

#endif
