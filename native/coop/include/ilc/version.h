#pragma once

#include <stdint.h>

#define ILC_MODULE_NAME "Ivalice Legacy Co-op"

// The mod's version, as on the README badge. Online refuses a game with another one.
#define ILC_MOD_VERSION "0.1.111"

#define ILC_VERSION_MAJOR 0u
#define ILC_VERSION_MINOR 0u
#define ILC_VERSION_PATCH 2u

// build.py passes the first 16 bytes of the module sources' SHA-256 as two 64-bit values; zero without them.
#ifndef ILC_SOURCE_ID0
#define ILC_SOURCE_ID0 0ull
#endif
#ifndef ILC_SOURCE_ID1
#define ILC_SOURCE_ID1 0ull
#endif
