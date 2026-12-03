#include "util/buildinfo.h"

#include "util/version.h"

#include <stdio.h>

#if defined(__has_include)
#  if __has_include("util/buildinfo_gen.h")
#    include "util/buildinfo_gen.h"
#  endif
#endif

#ifndef MURMUR_BUILD_COMMIT
#  define MURMUR_BUILD_COMMIT "unknown"
#endif
#ifndef MURMUR_BUILD_NUMBER
#  define MURMUR_BUILD_NUMBER 0
#endif
#ifndef MURMUR_BUILD_DATE
#  define MURMUR_BUILD_DATE "unknown"
#endif

const char *murmur_version(void) { return MURMUR_VERSION; }

const char *
murmur_build_describe(void)
{
   static char text[96];
   if (MURMUR_BUILD_NUMBER > 0) {
      snprintf(text, sizeof text, "v%s - build %d - %s - %s", MURMUR_VERSION,
               MURMUR_BUILD_NUMBER,
               MURMUR_BUILD_COMMIT, MURMUR_BUILD_DATE);
   } else {
      snprintf(text, sizeof text, "v%s - build %s - %s", MURMUR_VERSION, MURMUR_BUILD_COMMIT,
               MURMUR_BUILD_DATE);
   }
   return text;
}
