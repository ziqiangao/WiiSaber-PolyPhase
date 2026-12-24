// Use the platform's zlib implementation instead of unzipLIB's bundled one.
#if PLATFORM_WII
#include <zlib.h>

#include "UnzipEndian.inc"
#endif
