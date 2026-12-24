// Compile the unzipLIB C++ facade while keeping its bundled zlib source files
// outside the native addon's recursively scanned source directory.
#if PLATFORM_WII
#include "../ThirdParty/unzipLIB/src/unzipLIB.cpp"
#endif
