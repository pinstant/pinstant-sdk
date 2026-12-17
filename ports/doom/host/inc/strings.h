/* Host (Windows) stand-in for <strings.h>. Test harness only. */
#ifndef HOST_STRINGS_H
#define HOST_STRINGS_H
#include <string.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif
#endif
