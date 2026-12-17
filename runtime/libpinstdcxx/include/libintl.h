/* libintl.h - no message catalogues: messages are returned untranslated (libpinstdcxx). */
#ifndef _LIBINTL_H
#define _LIBINTL_H 1
#ifdef __cplusplus
extern "C" {
#endif
char *gettext(const char *msgid);
char *dgettext(const char *domain, const char *msgid);
char *textdomain(const char *domain);
char *bindtextdomain(const char *domain, const char *dir);
char *bind_textdomain_codeset(const char *domain, const char *codeset);
#ifdef __cplusplus
}
#endif
#endif
