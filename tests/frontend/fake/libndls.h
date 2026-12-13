/* What NesNspire's frontend uses of Ndless, for the PC test (tests/frontend/run.sh). */
#ifndef FAKE_LIBNDLS_H
#define FAKE_LIBNDLS_H
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
#define assert_ndless_rev(n) ((void) 0)
#define enable_relative_paths(argv) ((void) (argv))
void show_msgbox(const char *title, const char *text);
const char *get_documents_dir(void);   /* the program's folder (FAKE_DOCUMENTS: another) */
void refresh_osscr(void);
int on_key_pressed(void);
#ifdef __cplusplus
}
#endif
#endif
