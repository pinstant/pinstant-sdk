/* locale.h - the SDK libc's ("C" only), plus glibc's locale_t API in the glibc
   layout the prebuilt libstdc++ reads (libpinstdcxx: every locale is "C"). */
#include_next <locale.h>
#ifndef _PIN_CXX_LOCALE_H
#define _PIN_CXX_LOCALE_H
#include <features.h>
#ifdef __cplusplus
extern "C" {
#endif
struct __locale_data;
struct __locale_struct {
    struct __locale_data *__locales[13];
    const unsigned short int *__ctype_b;
    const int *__ctype_tolower;
    const int *__ctype_toupper;
    const char *__names[13];
};
typedef struct __locale_struct *__locale_t;
typedef __locale_t locale_t;
#define LC_CTYPE_MASK    (1 << LC_CTYPE)
#define LC_NUMERIC_MASK  (1 << LC_NUMERIC)
#define LC_TIME_MASK     (1 << LC_TIME)
#define LC_COLLATE_MASK  (1 << LC_COLLATE)
#define LC_MONETARY_MASK (1 << LC_MONETARY)
#define LC_MESSAGES_MASK (1 << LC_MESSAGES)
#define LC_ALL_MASK      0x1fbf
#define LC_GLOBAL_LOCALE ((locale_t)-1L)
locale_t newlocale(int mask, const char *name, locale_t base);
locale_t duplocale(locale_t l);
void     freelocale(locale_t l);
locale_t uselocale(locale_t l);
#ifdef __cplusplus
}
#endif
#endif
