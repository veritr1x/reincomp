/* dlfcn.h for Bunker's native code in the Switch loader: the loader's own module lookup
 * (shim_dl.c) under the usual names. MIT (see LICENSE). */
#ifndef BUNKER_COMPAT_DLFCN_H
#define BUNKER_COMPAT_DLFCN_H
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_NOLOAD 4
#define RTLD_GLOBAL 0x100
#define RTLD_DEFAULT ((void *)0)
typedef struct { const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr; } Dl_info;
#ifdef __cplusplus
extern "C" {
#endif
void *bunker_nx_dlopen(const char *name, int flags);
void *bunker_nx_dlsym(void *handle, const char *name);
int   bunker_nx_dladdr(const void *addr, Dl_info *info);
#ifdef __cplusplus
}
#endif
#define dlopen  bunker_nx_dlopen
#define dlsym   bunker_nx_dlsym
#define dladdr  bunker_nx_dladdr
#define dlclose(h) 0
#define dlerror() "not on the Switch"
#endif
