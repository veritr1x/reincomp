#ifndef NX_SHADER_CACHE_H
#define NX_SHADER_CACHE_H

#ifdef NIER_MAXWELL_ID
#include <stdint.h>
#include <stddef.h>
const void *nx_shader_get(const uint8_t key[20], size_t *size);
void nx_shader_put(const uint8_t key[20], const void *data, size_t size);
void nx_shader_cache_init(const char *path);
void nx_shader_cache_report(void);
void nx_shader_cache_close(void);
#else
static inline void nx_shader_cache_init(const char *path) { (void)path; }
static inline void nx_shader_cache_report(void) {}
static inline void nx_shader_cache_close(void) {}
#endif

#endif
