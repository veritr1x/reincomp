/* First launch and local services for a browser-built NRO. */
#ifndef NIER_NX_PACKAGE_H
#define NIER_NX_PACKAGE_H

int nx_package_start(const char *program);
void nx_package_stop(void);
const char *nx_package_assets(void);
void nx_package_identity(const char **player, const char **apk, const char **original);

#endif
