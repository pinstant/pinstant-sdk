// files.h - where guides live. Apps get only their own folders, so:
//   your own guides: the save folder's guides/ - on the card that is
//     pinstant/saves/org.pinstant.micro.guides/guides/<game id or title>/
//   downloads: the LOCAL folder's guides/ (the system drive: not synced to
//     the cloud), or the save folder on a console without a system drive.
// Paths carry their root: "save:guides/..." or "local:guides/...".
// SPDX-License-Identifier: MIT
#ifndef GD_FILES_H
#define GD_FILES_H
#include <stddef.h>

#define GD_DIR "guides"
#define GD_CARD_HINT "card: pinstant/saves/org.pinstant.micro.guides/guides/<game>/"
#define GD_ENTRIES 48

struct gd_entry {
    char name[96];            /* shown: the file name without its extension */
    char path[224];           /* "save:guides/..." / "local:guides/..." */
    int  kind;                /* gd_kind(): 1 txt, 2 md, 3 html */
};

/* Guide files for the game (any when id and title are empty): files in
 * matching folders and matching files at the top, in both roots. */
int   files_scan(const char *id, const char *title, struct gd_entry *out, int max);
char *files_load(const char *path, size_t *n);            /* malloc'd, NUL-terminated; NULL if missing */
/* Write dir/name atomically (local, else save); its path into out. 0 ok. */
int   files_save(const char *dir, const char *name, const char *data, size_t n, char *out, size_t cap);

char *save_load(const char *name);                       /* the app's save folder */
int   save_store(const char *name, const char *data, size_t n);
#endif
