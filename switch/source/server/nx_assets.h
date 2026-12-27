#ifndef NIER_NX_ASSETS_H
#define NIER_NX_ASSETS_H
#include <stddef.h>

int nx_assets_init(const char *root);
/* Returns the catalog length. The caller must verify the actual bytes. */
int nx_assets_download(const char *url, const char *tmp, char *file, size_t cap, char digest[33]);
void nx_assets_published(const char *path);
#endif
