/* unity_softinput.h -- the on-screen keyboard (unity_softinput.c).
 *
 * On Android the engine asks the Java UnityPlayer for a keyboard (showSoftInput) and gets the
 * text back through native callbacks. Here the request is kept until the main loop is between
 * two frames, the Switch software keyboard is shown, and the same callbacks deliver the text.
 * MIT (see LICENSE). */
#ifndef UNITY_SOFTINPUT_H
#define UNITY_SOFTINPUT_H

/* UnityPlayer.showSoftInput: remember the request. Any thread. `initial` and `placeholder` are
 * UTF-8 or NULL; `limit` is the character limit, 0 for none. */
void unity_softinput_show(const char *initial, int secure, const char *placeholder, int limit);
/* UnityPlayer.hideSoftInput: drop a request that has not been shown yet. */
void unity_softinput_hide(void);
/* Main loop, between two frames: shows the keyboard for a pending request and reports the
 * result to the engine. `env` and `player` are the fake JNIEnv and UnityPlayer object. */
void unity_softinput_frame(void *env, void *player);

#endif
