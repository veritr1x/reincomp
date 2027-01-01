#ifdef NIER_STANDALONE
#include "nier_webpage.h"
#include "rd_il2cpp.h"
#include "unity_jni.h"
#include "util.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

extern int screen_width, screen_height;
static struct {
  char id[128], url[512], transition[96];
  int x, y, w, h, shown, started, changed;
  unsigned serial;
  int max_scroll, dragging, interactive, tapped;
  float offset, finger, start_x, start_y;
} page;
static atomic_uint completion;
static Mutex page_lock;

static const char *string_arg(const uint64_t *a, int i) {
  const char *text = a[i] ? jni_string_utf((void *)a[i]) : NULL;
  return text ? text : "";
}

int nier_page_method(const char *cls) {
  return cls && !strcmp(cls, "com/onevcat/uniwebview/UniWebViewInterface");
}

float nier_page_dimension(const char *name) {
  if (!strcmp(name, "screenWidth")) return (float)screen_width;
  if (!strcmp(name, "screenHeight")) return (float)screen_height;
  return 0;
}

const char *nier_page_url(void) { return page.url; }

static void hide(void) {
  page.shown = 0;
  page.changed = 0;
  page.url[0] = 0;
  page.max_scroll = page.dragging = 0;
  page.started = 0;
  ++page.serial;
  completion = 0;
}

/* The APK creates one page at a time in a Unity dialog. Don't log URLs,
 * identifiers or headers and don't forward external addresses to a client. */
int nier_page_call(const char *name, const void *arguments) {
  if (!arguments || !name) return 0;
  const uint64_t *a = arguments;
  static const char *const names[] = {"init","setFrame","setSize","setPosition","load","reload",
                                     "show","hide","showWebViewDialog","destroy",NULL};
  const char *const *op = names;
  while (*op && strcmp(*op, name)) ++op;
  if (!*op) return 0;
  const char *id = string_arg(a, 0);
  if (!id[0] || strlen(id) >= sizeof page.id || strpbrk(id, "@\n\r")) return 0;
  int result = 0, load = 0;
  mutexLock(&page_lock);
  if (!strcmp(name, "init")) {
    hide();
    strcpy(page.id, id);
  }
  if (strcmp(page.id, id)) {
    mutexUnlock(&page_lock);
    return 0;
  }
  if (!strcmp(name, "init") || !strcmp(name, "setFrame")) {
    page.x = (int)a[1]; page.y = (int)a[2]; page.w = (int)a[3]; page.h = (int)a[4];
    debugPrintf("[page] bounds %d,%d %d x %d\n", page.x, page.y, page.w, page.h);
  } else if (!strcmp(name, "setSize")) {
    page.w = (int)a[1]; page.h = (int)a[2];
  } else if (!strcmp(name, "setPosition")) {
    page.x = (int)a[1]; page.y = (int)a[2];
  } else if (!strcmp(name, "load") || !strcmp(name, "reload")) {
    const char *url = !strcmp(name, "load") ? string_arg(a, 1) : page.url;
    if (url != page.url) snprintf(page.url, sizeof page.url, "%s", url);
    page.max_scroll = page.dragging = page.interactive = 0;
    page.offset = 0;
    page.started = 1;
    completion = 0;
    ++page.serial;
    load = 1;

  } else if (!strcmp(name, "show") || !strcmp(name, "hide") || !strcmp(name, "showWebViewDialog")) {
    int dialog = !strcmp(name, "showWebViewDialog");
    page.shown = dialog ? !!a[1] : !strcmp(name, "show");
    page.changed = !dialog;
    if (!dialog) snprintf(page.transition, sizeof page.transition, "%s", string_arg(a, 4));
    result = 1;
  } else if (!strcmp(name, "destroy")) {
    hide();
    page.id[0] = 0;
  }
  unsigned serial = page.serial;
  mutexUnlock(&page_lock);
  if (load) {
    const char *origin = strstr(page.url, "://");
    const char *path = origin ? strchr(origin + 3, '/') : page.url;
    /* The local Go service validates the route and strips session fields. */
    int information = path && strstr(path, "/information");
    int summons = path && (strstr(path, "/gacha/box") || strstr(path, "/gacha-detail") ||
                           strstr(path, "/gacha-rate") || information);
    if (path && *path == '/' && !strpbrk(path, "\n\r\"\\") &&
        (summons || strstr(path, "termsofuse") || strstr(path, "privacy"))) {
      debugPrintf("[page] open %s\n", information ? "notices" : summons ? "summons" : strstr(path, "privacy") ? "privacy" : "terms");
      nier_page_request(serial, path);
    } else {
      debugPrintf("[page] unhandled game page\n");
      nier_page_loaded(serial, 0, 0, 0);
    }
  }
  return result;
}

void nier_page_loaded(unsigned id, int ok, int rows, int navigation) {
  mutexLock(&page_lock);
  if (id == page.serial) {
    page.max_scroll = rows > DETAILS_H ? rows - DETAILS_H : 0;
    page.interactive = ok && rows && strstr(page.url, "/information");
    page.offset = page.dragging = 0;
    if (!navigation) completion = ok ? 1 : 2;
  }
  mutexUnlock(&page_lock);
}

int nier_page_bounds(unsigned id, int *x, int *y, int *w, int *h, int *offset) {
  mutexLock(&page_lock);
  int visible = id != page.serial ? -1 : page.shown && page.w > 0 && page.h > 0;
  *x = page.x; *y = page.y; *w = page.w; *h = page.h;
  *offset = (int)page.offset;
  mutexUnlock(&page_lock);
  return visible;
}

static void scroll_by(float delta) {
  page.offset += delta;
  if (page.offset < 0) page.offset = 0;
  if (page.offset > page.max_scroll) page.offset = page.max_scroll;
}

int nier_page_scroll(uint64_t held, float stick) {
  if (held & HidNpadButton_Down) stick = -1;
  if (held & HidNpadButton_Up) stick = 1;
  if (stick > -0.2f && stick < 0.2f) return 0;
  mutexLock(&page_lock);
  int scrollable = page.shown && page.max_scroll;
  if (scrollable) scroll_by(-stick * 8);
  mutexUnlock(&page_lock);
  return scrollable;
}

/* Unity touch coordinates start at the bottom. Only consume drags that
 * start inside the web content. The game's Close button stays usable. */
int nier_page_touch(int down, float x, float y) {
  mutexLock(&page_lock);
  y = screen_height - y;
  int capture = page.dragging;
  if (!page.shown || !(page.max_scroll || page.interactive) || page.w <= 0 || page.h <= 0) {
    page.dragging = 0;
  } else if (!down) {
    if (page.dragging && page.interactive && page.tapped) {
      char tap[48];
      snprintf(tap, sizeof tap, "tap %d %d", (int)((page.start_x - page.x) * DETAILS_W / page.w),
               (int)((page.start_y - page.y) * DETAILS_H / page.h + page.offset));
      nier_page_request(page.serial, tap);
    }
    page.dragging = 0;
  } else if (page.dragging) {
    float dx = x - page.start_x, dy = y - page.start_y;
    if (dx * dx + dy * dy > 64) page.tapped = 0;
    scroll_by((page.finger - y) * DETAILS_H / page.h);
    page.finger = y;
  } else if (x >= page.x && x < page.x + page.w && y >= page.y && y < page.y + page.h) {
    page.dragging = capture = 1;
    page.tapped = 1;
    page.start_x = x;
    page.start_y = page.finger = y;
  }
  mutexUnlock(&page_lock);
  return capture;
}

static void notify(void *listener, const char *id, const char *event, const char *data) {
  char line[1024];
  int n = snprintf(line, sizeof line, "%s@%s@%s", id, event, data);
  if (n < 0 || (size_t)n >= sizeof line) return;
  void (*send)(void *, void *, void *, int) =
    g_il2cpp.resolve_icall("UnityEngine.GameObject::SendMessage");
  if (send) send(listener, g_il2cpp.string_new("OnJavaMessage"), g_il2cpp.string_new(line), 1);
}

void nier_page_frame(void) {
  if (!page.started && !page.changed && !completion) return;
  if (!g_il2cpp.string_new || !g_il2cpp.resolve_icall) return;
  void *(*find)(void *) = g_il2cpp.resolve_icall("UnityEngine.GameObject::Find");
  void *listener = find ? find(g_il2cpp.string_new("UniWebViewAndroidStaticListener")) : NULL;
  if (!listener) return;
  /* Take the events off the queue before calling Unity: a callback may
   * synchronously destroy this page or open the next dialog. */
  mutexLock(&page_lock);
  __typeof__(page) current = page;
  page.started = page.changed = 0;
  unsigned done = atomic_exchange(&completion, 0);
  mutexUnlock(&page_lock);
  if (current.started) notify(listener, current.id, "PageStarted", current.url);
  if (current.changed) notify(listener, current.id,
      current.shown ? "ShowTransitionFinished" : "HideTransitionFinished", current.transition);
  if (done) {
    char message[768];
    int ok = done == 1 && !strpbrk(current.url, "\r\n\"\\");
    snprintf(message, sizeof message, "{\"identifier\":\"\",\"resultCode\":\"%s\",\"data\":\"%s\"}",
             ok ? "200" : "-1", ok ? current.url : "");
    notify(listener, current.id, ok ? "PageFinished" : "PageErrorReceived", message);
    debugPrintf("[page] %s delivered\n", ok ? "load" : "error");
  }
}
#endif
