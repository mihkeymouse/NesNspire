/* NesNspire: gpSP's generated build id header (its Makefile's nspire_build_id.h), for the vendored
 * nspire_padlog.c and nspire_bt_glue.c (__has_include): the Makefile writes NES_BUILD_GIT and NES_BUILD_DATE
 * into build/nes_build_id.h. */
#if defined(__has_include)
#if __has_include("nes_build_id.h")
#include "nes_build_id.h"   /* build/nes_build_id.h: the Makefile's (dev/build_id.sh) */
#endif
#endif
#ifndef NES_BUILD_GIT
#define NES_BUILD_GIT "unknown"
#endif
#ifndef NES_BUILD_DATE
#define NES_BUILD_DATE "unknown"
#endif
#define NSPIRE_BUILD_GIT    NES_BUILD_GIT
#define NSPIRE_BUILD_DATE   NES_BUILD_DATE
#ifdef NSPIRE_NO_USBPAD
#define NSPIRE_BUILD_PADS   0
#define NSPIRE_BUILD_DRIVER "not built"
#else
#define NSPIRE_BUILD_PADS   1
#ifndef NES_BUILD_DRIVER
#define NES_BUILD_DRIVER "nspire-usbpad (third_party/README.md)"
#endif
#define NSPIRE_BUILD_DRIVER NES_BUILD_DRIVER
#endif
