// version.h: the version number, in one place. engine/core.cpp turns it into VERSION and
// resources/optimizer.rc into the exe's version info (Properties > Details), so the two never drift.
// Bump rules: a big update raises MINOR and resets PATCH to 0; a small one raises PATCH by 1.
#pragma once

#define OPT_VER_MAJOR 3
#define OPT_VER_MINOR 4
#define OPT_VER_PATCH 0

#define OPT_STR2(x) #x
#define OPT_STR(x) OPT_STR2(x)
#define OPT_VERSION_STR OPT_STR(OPT_VER_MAJOR) "." OPT_STR(OPT_VER_MINOR) "." OPT_STR(OPT_VER_PATCH)
