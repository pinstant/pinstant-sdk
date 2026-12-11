// host compat for MSVC CRT
#pragma once
#include <string.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
