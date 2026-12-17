/* ctype.h - the SDK libc's, plus glibc's class bits (libstdc++'s ctype_base) and
   the *_l functions (libpinstdcxx). */
#include_next <ctype.h>
#ifndef _PIN_CXX_CTYPE_H
#define _PIN_CXX_CTYPE_H
#include <locale.h>
#ifdef __cplusplus
extern "C" {
#endif
#define _PIN_ISbit(bit) ((bit) < 8 ? ((1 << (bit)) << 8) : ((1 << (bit)) >> 8))
enum {
    _ISupper = _PIN_ISbit(0), _ISlower = _PIN_ISbit(1), _ISalpha = _PIN_ISbit(2),
    _ISdigit = _PIN_ISbit(3), _ISxdigit = _PIN_ISbit(4), _ISspace = _PIN_ISbit(5),
    _ISprint = _PIN_ISbit(6), _ISgraph = _PIN_ISbit(7), _ISblank = _PIN_ISbit(8),
    _IScntrl = _PIN_ISbit(9), _ISpunct = _PIN_ISbit(10), _ISalnum = _PIN_ISbit(11)
};
const unsigned short **__ctype_b_loc(void);
const int **__ctype_tolower_loc(void);
const int **__ctype_toupper_loc(void);
int isalpha_l(int c, locale_t l); int isdigit_l(int c, locale_t l);
int isspace_l(int c, locale_t l); int isupper_l(int c, locale_t l);
int islower_l(int c, locale_t l); int toupper_l(int c, locale_t l);
int tolower_l(int c, locale_t l);
#ifdef __cplusplus
}
#endif
#endif
