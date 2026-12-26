/* nier_octo_http.h -- the game's asset downloader, natively (nier_octo_http.c).
 *
 * On Android, Octo (the asset system) downloads every file through a small Java helper,
 * jp.qualiarts.octo.lib.Http, and polls the object it returns. The fake JNI hands that class
 * and its two result objects over to this module; the counterpart on the Windows host is
 * host/octo_http.h. MIT (see LICENSE). */
#ifndef NIER_OCTO_HTTP_H
#define NIER_OCTO_HTTP_H

#include <stdint.h>

/* 1 if `obj` is one of this module's Java objects (a download task or its result). */
int nier_octo_is_handle(const void *obj);
/* Java class name of such an object, for GetObjectClass. */
const char *nier_octo_class_of(const void *obj);
/* 1 if the static method (class, name) belongs here: Http.downloadFile. */
int nier_octo_is_static(const char *cls, const char *name);

/* Http.downloadFile(url, path[, overwrite], callback): starts the download and returns its
 * task object. `url` and `path` are UTF-8. */
void *nier_octo_download(const char *url, const char *path);
/* Method calls on a handle, by name. object: getResult. integer: isError. void: abort. */
void    *nier_octo_call_object(void *recv, const char *name);
uint64_t nier_octo_call_int(void *recv, const char *name);
void     nier_octo_call_void(void *recv, const char *name);
/* Field reads on a result object. integer: isComplete, isIoError, statusCode, contentLength,
 * writtenLength. text: md5, errorCode, errorMessage -- NULL when the field is null, else UTF-8
 * that stays valid for the life of the object. */
uint64_t    nier_octo_field_int(void *recv, const char *name);
const char *nier_octo_field_text(void *recv, const char *name);

#endif
