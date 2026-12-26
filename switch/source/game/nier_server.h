/* nier_server.h -- points the game at a Bunker / Lunar Tear server (nier_server.c).
 *
 * The Switch counterpart of the Windows host's server profile (host/server_profile.h):
 *  - the server's address replaces the retired official hosts in global-metadata.dat;
 *  - the game's own gRPC library (libgrpc_csharp_ext.so, optional) is loaded as a module;
 *  - the channel the game opens to "<host>:443" is sent to the server's gRPC port.
 * The address comes from server.txt in the game folder (host=, grpc_port=, web_port=); the
 * default is this machine, on the Windows launcher's ports. MIT (see LICENSE). */
#ifndef NIER_SERVER_H
#define NIER_SERVER_H

/* Reads server.txt. Call once, before the engine starts. */
void nier_server_init(void);
/* Rewrites the address literals in the extracted metadata; safe to call repeatedly. `path` is
 * the file being opened: anything but global-metadata.dat is ignored. */
void nier_server_patch_metadata(const char *path);
/* dlsym hook: the wrapper for a gRPC channel-create export, or `fn` itself for other names. */
void *nier_server_wrap_export(const char *name, void *fn);

#endif
