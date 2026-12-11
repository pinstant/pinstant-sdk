/* host stand-in (Windows has no strings.h). MIT. */
#include <string.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif
