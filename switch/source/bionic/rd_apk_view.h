/* Independent streams over the read-only game archive. */
#ifndef RD_APK_VIEW_H
#define RD_APK_VIEW_H

#include <stdio.h>

/* Install after preparing the package and before entering Unity. */
int rd_apk_view_start(void);
void rd_apk_view_stop(void);

/* Return NULL for other paths, other modes or a failed open. The caller
 * falls back to normal fopen in each of those cases. */
FILE *rd_apk_view_open(const char *path, const char *mode);

#endif
