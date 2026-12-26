/* android/log.h for Bunker's native code in the Switch loader: its log lines go to the
 * loader's debug log (nier_bunker_nx.c). MIT (see LICENSE). */
#ifndef BUNKER_COMPAT_ANDROID_LOG_H
#define BUNKER_COMPAT_ANDROID_LOG_H
enum { ANDROID_LOG_VERBOSE = 2, ANDROID_LOG_DEBUG, ANDROID_LOG_INFO, ANDROID_LOG_WARN, ANDROID_LOG_ERROR };
#ifdef __cplusplus
extern "C" {
#endif
int __android_log_print(int prio, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#ifdef __cplusplus
}
#endif
#endif
