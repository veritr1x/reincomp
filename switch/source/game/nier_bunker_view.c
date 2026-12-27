/* Display Bunker's actual web pages. Browser and transport work always
 * stay off the Unity and graphics threads. */
#include "rd_game.h"
#include "nier_bunker_view.h"
#include "nier_webpage.h"
#ifdef NIER_BUNKER_PATCHES
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <switch.h>
#include <GLES3/gl3.h>
#include <turbojpeg.h>

#include "nx_net.h"
#include "rd_overlay.h"
#include "unity_softinput.h"
#include "util.h"

#define VIEW_CONFIG RD_GAME_HOME "/bunker-view.txt"
enum { WIDTH = 1280, HEIGHT = 720, MAX_IMAGE = 2 * 1024 * 1024, QUEUE = 32 };
enum { CLICK = 1, BACK = 2, NEXT = 4, PREV = 8, ENTER = 16, HOME = 32, TEXT = 64, INPUT_ONLY = 256 };
enum { TEXT_CAP = 513 };
typedef struct { uint16_t x, y, wheel, flags; } Input;
_Static_assert(sizeof(Input) == 8, "NXUI2 input size");
extern int screen_width, screen_height;

/* The game thread owns the thread handle and starts a new worker only once
 * the previous one has exited. The GL thread exclusively owns the texture.
 * Ownership of a decoded frame passes through pending by atomic exchange. */
#ifndef NIER_STANDALONE
static Thread worker;
#endif
static int running;
static atomic_int active, finished;
static _Atomic(unsigned char *) pending, spare;
static atomic_uint revision;
static atomic_uint_fast64_t opened;
static atomic_uint cursor;
#ifndef NIER_STANDALONE
static struct sockaddr_in server;
static char hello[sizeof("NXUI2 ") + 32];
#endif
static struct {
  Mutex lock;
  Input items[QUEUE], latest;
  char text[QUEUE][TEXT_CAP];
  unsigned head, tail;
  int wheel;
} input;
static float x, y;
static uint64_t previous, tick;
static int touching, wait_release, wait_a;

static uint64_t now_ms(void) { return armTicksToNs(armGetSystemTick()) / 1000000; }

#ifdef NIER_STANDALONE
#include "battle_mods.h"
#include "config.h"

/* The game thread is the only writer of Bunker's gameplay preferences.
 * The embedded web worker may request a change, never call Unity. */
enum { MOD_SURVIVE = 1, MOD_HIT = 2, MOD_SKILLS = 4, SHOW_FPS = 8, FAST_CURSOR = 16, MOD_FLAGS = 7 };
static atomic_uint settings, commands, jump_to;
static atomic_int show_fps = -1;
static int fast_cursor;

int nier_view_show_fps(int initial) {
  int choice = show_fps;
  return choice < 0 ? initial : choice;
}

static void web_settings(void) {
  unsigned toggle = atomic_exchange(&commands, 0);
  BattleMods mods = battle_mods_get();
  if (toggle & MOD_FLAGS) {
    if (toggle & MOD_SURVIVE) mods.no_death = !mods.no_death;
    if (toggle & MOD_HIT) mods.one_hit = !mods.one_hit;
    if (toggle & MOD_SKILLS) mods.zero_cooldown = !mods.zero_cooldown;
    battle_mods_set(mods);
  }
  if (toggle & SHOW_FPS) show_fps = !nier_view_show_fps(config.debug_fps_counter);
  if (toggle & FAST_CURSOR) fast_cursor = !fast_cursor;
  settings = (mods.no_death ? MOD_SURVIVE : 0) | (mods.one_hit ? MOD_HIT : 0) |
             (mods.zero_cooldown ? MOD_SKILLS : 0) | (fast_cursor ? FAST_CURSOR : 0) |
             (nier_view_show_fps(config.debug_fps_counter) ? SHOW_FPS : 0);
}

/* Private call from Bunker's web worker. No network, JPEG conversion, or
 * pointers kept into the Go heap. Each response belongs to one opening of
 * the panel. An old page cannot replace a new one after a close/reopen. */
static CondVar browser_ready;
static unsigned opening;
static int closing, refreshed, player_saved;
static char request_path[512];
static unsigned request_id;
typedef struct {
  unsigned id;
  unsigned char rgba[WIDTH * HEIGHT * 4];
} BrowserImage;
static _Atomic(BrowserImage *) game_frame;

void nier_page_request(unsigned id, const char *path) {
  mutexLock(&input.lock);
  request_id = id;
  snprintf(request_path, sizeof request_path, "%s", path);
  condvarWakeOne(&browser_ready);
  mutexUnlock(&input.lock);
}

long nier_view_exchange(int op, unsigned session, void *buffer, long length) {
  if (op == 0) {
    if (!buffer || length < 12 + TEXT_CAP) return -22;
    unsigned char *dst = buffer;
    mutexLock(&input.lock);
    while (!request_id && !opening && !closing && !refreshed && !player_saved &&
           input.head == input.tail && !input.wheel)
      condvarWait(&browser_ready, &input.lock);
    if (player_saved) {
      player_saved = 0;
      mutexUnlock(&input.lock);
      return 6;
    }
    if (refreshed) {
      refreshed = 0;
      mutexUnlock(&input.lock);
      return 5;
    }
    if (request_id) {
      memcpy(dst, &request_id, sizeof request_id);
      memcpy(dst + 12, request_path, sizeof request_path);
      request_id = 0;
      mutexUnlock(&input.lock);
      return 4;
    }
    int kind = opening ? 1 : closing ? 3 : 2;
    unsigned id = revision;
    memcpy(dst, &id, sizeof id);
    if (kind == 2) {
      unsigned slot = input.head % QUEUE;
      Input event = input.head == input.tail ? input.latest : input.items[input.head++ % QUEUE];
      event.wheel = htons((uint16_t)input.wheel);
      input.wheel = 0;
      memcpy(dst + 4, &event, sizeof event);
      if (ntohs(event.flags) & TEXT) memcpy(dst + 12, input.text[slot], TEXT_CAP);
    }
    opening = closing = 0;
    mutexUnlock(&input.lock);
    return kind;
  }
  if (op == 1) {
    if (!buffer || length != WIDTH * HEIGHT * 4) return -22;
    if (!active || revision != session) return 0;
    unsigned char *rgba = atomic_exchange(&spare, NULL);
    if (!rgba) rgba = malloc(WIDTH * HEIGHT * 4);
    if (!rgba) return -12;
    memcpy(rgba, buffer, length);
    mutexLock(&input.lock);
    if (active && revision == session) rgba = atomic_exchange(&pending, rgba);
    mutexUnlock(&input.lock);
    free(rgba);
    return 0;
  }
  if (op == 4) {
    BrowserImage *frame = NULL;
    if (buffer && length == WIDTH * HEIGHT * 4) frame = malloc(sizeof *frame);
    if (frame) {
      frame->id = session;
      memcpy(frame->rgba, buffer, length);
      free(atomic_exchange(&game_frame, frame));
    }
    nier_page_loaded(session, frame != NULL);
    return 0;
  }
  if (op == 7 || op == 8) {
    mutexLock(&input.lock);
    if (op == 7) refreshed = 1;
    else player_saved = 1;
    condvarWakeOne(&browser_ready);
    mutexUnlock(&input.lock);
    return 0;
  }
  if (op == 5 || op == 6) {
    if (length != 4 || !buffer || !active || session != revision) return -22;
    uint32_t value;
    memcpy(&value, buffer, sizeof value);
    if (op == 5) {
      if (value & ~(MOD_FLAGS | SHOW_FPS | FAST_CURSOR)) return -22;
      mutexLock(&input.lock);
      if (value && active && session == revision) atomic_fetch_xor(&commands, value);
      unsigned result = settings ^ commands;
      mutexUnlock(&input.lock);
      return (long)result;
    }
    if ((value & 65535u) >= WIDTH || (value >> 16) >= HEIGHT) return -22;
    jump_to = value;
    return 0;
  }
  if (op != 2 && op != 3) return -22;
  mutexLock(&input.lock);
  if (active && revision == session) finished = op == 2 ? VIEW_CLOSED : VIEW_FAILED;
  mutexUnlock(&input.lock);
  return 0;
}
#else
static int connect_view(void) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  int yes = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0 && !fcntl(fd, F_SETFL, flags | O_NONBLOCK)) {
    if (!connect(fd, (struct sockaddr *)&server, sizeof server)) return fd;
    if (errno == EINPROGRESS || errno == EWOULDBLOCK) {
      uint64_t end = now_ms() + 3000;
      while (active && now_ms() < end) {
        struct pollfd p = { .fd = fd, .events = POLLOUT };
        int n = poll(&p, 1, 0);
        if (n < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
        if (p.revents & POLLOUT) {
          int error = 0;
          socklen_t len = sizeof error;
          if (!getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) && !error) return fd;
          break;
        }
        svcSleepThread(2000000);
      }
    }
  }
  close(fd);
  return -1;
}

static int send_input(int fd, int request_frame);

static int transfer(int fd, void *data, size_t size, int writing) {
  unsigned char *p = data;
  uint64_t end = now_ms() + 12000;
  while (size && active && now_ms() < end) {
    /* A tap or scroll need not wait behind a full image. The send path does
     * not recurse and the relay replies only to explicit frame requests. */
    if (!writing && !send_input(fd, 0)) return 0;
    size_t len = size > NX_NET_MAX_IO ? NX_NET_MAX_IO : size;
    ssize_t n = writing ? send(fd, p, len, 0) : recv(fd, p, len, 0);
    if (n > 0) { p += n; size -= (size_t)n; }
    else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
      svcSleepThread(2000000);
    else break;
  }
  return !size;
}

static int send_input(int fd, int request_frame) {
  char text[TEXT_CAP];
  mutexLock(&input.lock);
  if (!request_frame && input.head == input.tail && !input.wheel) {
    mutexUnlock(&input.lock);
    return 1;
  }
  unsigned slot = input.head % QUEUE;
  Input event = input.head == input.tail ? input.latest : input.items[input.head++ % QUEUE];
  if (ntohs(event.flags) & TEXT) memcpy(text, input.text[slot], TEXT_CAP);
  event.wheel = htons((uint16_t)input.wheel);
  input.wheel = 0;
  mutexUnlock(&input.lock);
  if (!request_frame) event.flags |= htons(INPUT_ONLY);
  if (!transfer(fd, &event, sizeof event, 1)) return 0;
  if (ntohs(event.flags) & TEXT) {
    size_t n = strlen(text);
    uint16_t length = htons((uint16_t)n);
    if (!transfer(fd, &length, sizeof length, 1) || !transfer(fd, text, n, 1)) return 0;
  }
  return 1;
}

static void stream(void *unused) {
  (void)unused;
  int fd = connect_view(), result = VIEW_FAILED;
  unsigned char *encoded = NULL;
  tjhandle decoder = NULL;
  if (fd >= 0 && transfer(fd, hello, sizeof hello - 1, 1)) {
    encoded = malloc(MAX_IMAGE);
    decoder = tjInitDecompress();
  }
  uint64_t connected = now_ms(), start = connected;
  unsigned frames = 0, responses = 0;
  int first = 1;
  while (active && decoder && encoded) {
    uint32_t size;
    if (!send_input(fd, 1) || !transfer(fd, &size, sizeof size, 0)) break;
    responses++;
    size = ntohl(size);
    if (size == UINT32_MAX) { result = VIEW_CLOSED; break; }
    if (!size && !first) continue;
    if (!size || size > MAX_IMAGE || !transfer(fd, encoded, size, 0)) break;
    uint64_t received = now_ms();
    int w, h, subsample, colorspace;
    if (tjDecompressHeader3(decoder, encoded, size, &w, &h, &subsample, &colorspace) ||
        w != WIDTH || h != HEIGHT) break;
    unsigned char *rgba = atomic_exchange(&spare, NULL);
    if (!rgba) rgba = malloc(WIDTH * HEIGHT * 4);
    if (!rgba || tjDecompress2(decoder, encoded, size, rgba, WIDTH, 0, HEIGHT, TJPF_RGBA, TJFLAG_FASTDCT | TJFLAG_FASTUPSAMPLE)) {
      free(rgba);
      break;
    }
    free(atomic_exchange(&pending, rgba));
    if (first) debugPrintf("[bunker] Overview connected (%dx%d) setup=%llu transfer=%llu decode=%llu ms\n",
                           w, h, (unsigned long long)(connected - opened), (unsigned long long)(received - connected),
                           (unsigned long long)(now_ms() - received));
    ++frames;
    if (now_ms() - start >= 5000) {
      debugPrintf("[bunker] web frames=%u input polls=%u in %llu ms\n", frames, responses,
                  (unsigned long long)(now_ms() - start));
      start = now_ms();
      frames = responses = 0;
    }
    first = 0;
  }
  if (fd >= 0) close(fd);
  if (decoder) tjDestroy(decoder);
  free(encoded);
  finished = result;
}

#endif

int nier_view_open(void) {
  if (running) return 1;
#ifdef NIER_STANDALONE
  mutexLock(&input.lock);
#else
  if (!nx_net_is_up()) return 0;
  FILE *file = fopen(VIEW_CONFIG, "rb");
  if (!file) return 0;
  char line[96], host[16], token[33], extra;
  unsigned port;
  int ok = fgets(line, sizeof line, file) &&
           sscanf(line, "%15[0-9.] %5u %32[0-9a-f] %c", host, &port, token, &extra) == 3 &&
           strlen(token) == 32 && port && port <= 65535;
  fclose(file);
  server = (struct sockaddr_in){ .sin_len = sizeof server, .sin_family = AF_INET };
  if (!ok || inet_pton(AF_INET, host, &server.sin_addr) != 1) return 0;
  server.sin_port = htons((uint16_t)port);
  snprintf(hello, sizeof hello, "NXUI2 %s", token);
#endif
  x = WIDTH / 2;
  y = HEIGHT / 2;
  cursor = (WIDTH / 2) | ((HEIGHT / 2) << 16);
  input.head = input.tail = 0;
  input.wheel = 0;
  input.latest = (Input){ htons(WIDTH / 2), htons(HEIGHT / 2), 0, 0 };
  previous = UINT64_MAX;
  touching = 0;
  wait_release = wait_a = 1;
  tick = now_ms();
  opened = tick;
  ++revision;
  finished = 0;
#ifdef NIER_STANDALONE
  web_settings();
  jump_to = 0;
  active = 1;
  opening = revision;
  closing = 0;
  condvarWakeOne(&browser_ready);
  mutexUnlock(&input.lock);
#else
  /* Idle priority on the main core can starve behind Unity for hundreds
   * of milliseconds. Use the same placement as the video decoder. */
  u64 mask = 0;
  if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0))) mask = 0;
  int core = (mask & (1ull << 1)) ? 1 : -2;
  if (R_FAILED(threadCreate(&worker, stream, NULL, NULL, 0x20000, 0x2C, core))) return 0;
  active = 1;
  if (R_FAILED(threadStart(&worker))) {
    active = 0;
    threadClose(&worker);
    return 0;
  }
#endif
  running = 1;
  debugPrintf("[bunker] opening Overview\n");
  return 1;
}

/* Coalesce pointer movement. Retain the down and up edges of a tap even
 * when both arrive between browser frames. Always leave room for a release. */
static void publish(unsigned flags, int wheel, const char *text) {
  if (text) flags |= TEXT;
  if (touching || (!wait_a && (previous & HidNpadButton_A))) flags |= CLICK;
  cursor = (unsigned)x | ((unsigned)y << 16);
  Input event = { htons((uint16_t)x), htons((uint16_t)y), 0, htons((uint16_t)flags) };
  mutexLock(&input.lock);
  /* A held stick can generate 60 events/s. Accumulate its displacement so it
   * can't fill the button queue or keep scrolling after the stick stops. */
  input.wheel += wheel;
  if (input.wheel < -1440) input.wheel = -1440;
  if (input.wheel > 1440) input.wheel = 1440;
  int edge = (ntohs(input.latest.flags) ^ flags) & CLICK;
  if (edge || (flags & ~CLICK)) {
    unsigned queued = input.tail - input.head;
    if (queued < QUEUE - 1 || (queued < QUEUE && edge && !(flags & CLICK))) {
      if (text) memcpy(input.text[input.tail % QUEUE], text, strlen(text) + 1);
      input.items[input.tail++ % QUEUE] = event;
    }
  }
  input.latest = (Input){ event.x, event.y, 0, htons((uint16_t)(flags & CLICK)) };
#ifdef NIER_STANDALONE
  if (input.head != input.tail || input.wheel) condvarWakeOne(&browser_ready);
#endif
  mutexUnlock(&input.lock);
}

static float axis(float v) { return fabsf(v) < .18f ? 0.f : v * fabsf(v); }
static float clamp(float v, int limit) { return fminf(fmaxf(v, 0.f), (float)(limit - 1)); }

int nier_view_pad(uint64_t held, float dx, float dy, float scroll) {
  if (!running) return VIEW_OFF;
#ifdef NIER_STANDALONE
  mutexLock(&input.lock);
  web_settings();
  mutexUnlock(&input.lock);
  unsigned jump = atomic_exchange(&jump_to, 0);
  if (jump && !touching) {
    x = (float)(jump & 65535u);
    y = (float)(jump >> 16);
  }
#endif
  int result = finished;
  if (result) {
#ifndef NIER_STANDALONE
    threadWaitForExit(&worker);
    threadClose(&worker);
#endif
    running = 0;
    free(atomic_exchange(&pending, NULL));
    if (!atomic_exchange(&active, 0)) return VIEW_OFF;
    return result;
  }
  if (!active) return VIEW_OFF;
  uint64_t down = held & ~previous;
  previous = held;
  if (!(held & HidNpadButton_A)) wait_a = 0;
  if ((down & HidNpadButton_Plus) && !(held & HidNpadButton_Minus)) {
#ifdef NIER_STANDALONE
    mutexLock(&input.lock);
    active = running = 0;
    opening = 0;
    input.head = input.tail;
    input.wheel = 0;
    closing = 1;
    free(atomic_exchange(&pending, NULL));
    condvarWakeOne(&browser_ready);
    mutexUnlock(&input.lock);
#else
    active = 0;
#endif
    debugPrintf("[bunker] view closed\n");
    return VIEW_CLOSED;
  }
  uint64_t now = now_ms();
  float dt = fminf((float)(now - tick), 50.f);
  tick = now;
#ifdef NIER_STANDALONE
  if (fast_cursor) dt *= 1.6f;
#endif
  if (!touching) {
    x = clamp(x + axis(dx) * dt, WIDTH);
    y = clamp(y - axis(dy) * dt, HEIGHT);
  }
  unsigned flags = 0;
  if (down & HidNpadButton_B) flags |= BACK;
  if (down & (HidNpadButton_R | HidNpadButton_Right)) flags |= NEXT;
  if (down & (HidNpadButton_L | HidNpadButton_Left)) flags |= PREV;
  if (down & HidNpadButton_ZR) flags |= ENTER;
  if ((down & (HidNpadButton_Minus | HidNpadButton_Y)) ||
      ((down & HidNpadButton_Plus) && (held & HidNpadButton_Minus))) flags |= HOME;
  if (held & HidNpadButton_Up) scroll = 1;
  if (held & HidNpadButton_Down) scroll = -1;
  char text[TEXT_CAP];
  if ((down & HidNpadButton_X) && nx_keyboard_text(text, sizeof text, "", "Bunker", 128, 0))
    publish(flags, 0, text);
  else
    publish(flags, (int)(-axis(scroll) * dt), NULL);
  return VIEW_ACTIVE;
}

int nier_view_touch(int down, float tx, float ty) {
  if (!down) wait_release = 0;
  if (!active) {
    if (touching) { touching = 0; wait_release = down; }
    return wait_release;
  }
  if (wait_release || screen_width <= 0 || screen_height <= 0) return 1;
  if (down) {
    x = clamp(tx * WIDTH / screen_width, WIDTH);
    y = clamp((screen_height - ty) * HEIGHT / screen_height, HEIGHT);
  }
  if (touching || down) { touching = down; publish(0, 0, NULL); }
  return 1;
}

/* Only the GL thread uploads frames. Unity may leave a pixel unpack buffer
 * or a subimage layout bound. Restore both after the upload. */
static void upload(GLuint *tex, unsigned char *rgba) {
  GLint binding, unpack, row, pixels, rows, alignment;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
  glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
  glGetIntegerv(GL_UNPACK_ROW_LENGTH, &row);
  glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &pixels);
  glGetIntegerv(GL_UNPACK_SKIP_ROWS, &rows);
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  if (!*tex) {
    glGenTextures(1, tex);
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, WIDTH, HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  } else {
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  }
  glBindTexture(GL_TEXTURE_2D, (GLuint)binding);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, pixels);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, rows);
  glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
}

#ifdef NIER_STANDALONE
/* Unity owns the frame and buttons around its page. Only draw inside the
 * rectangle that it passed to UniWebView, leaving the game touchable. */
static void draw_game_page(void) {
  static GLuint tex;
  static unsigned shown;
  BrowserImage *ready = atomic_exchange(&game_frame, NULL);
  if (ready) {
    shown = ready->id;
    upload(&tex, ready->rgba);
    free(ready);
  }
  int left, top, w, h;
  if (!tex || !nier_page_bounds(shown, &left, &top, &w, &h)) return;
  if (screen_width <= 0 || screen_height <= 0 || !rd_overlay_begin(screen_width, screen_height)) return;
  float xy[] = {left,top,left+w,top,left,top+h,left+w,top+h};
  static const float uv[] = {0,0,1,0,0,1,1,1};
  rd_overlay_textured(RD_OVERLAY_STRIP, tex, xy, uv, 4, 0, 0, 1);
  rd_overlay_end();
}
#endif

int nier_view_draw(void) {
#ifdef NIER_STANDALONE
  if (!active) draw_game_page();
#endif
  static GLuint tex;
  static unsigned drawn;
  unsigned current = revision;
  if (!active || drawn != current) {
    if (tex) { glDeleteTextures(1, &tex); tex = 0; }
    free(atomic_exchange(&spare, NULL));
    drawn = current;
    if (!active) return 0;
  }
  unsigned char *rgba = atomic_exchange(&pending, NULL);
  if (rgba) {
    int first = !tex;
    upload(&tex, rgba);
    free(atomic_exchange(&spare, rgba));
    if (first) debugPrintf("[bunker] first Overview frame in %llu ms\n",
                           (unsigned long long)(now_ms() - opened));
  }
  if (!tex) return 1;
  if (!rd_overlay_begin(screen_width, screen_height)) return 0;
  float w = (float)screen_width, h = (float)screen_height;
  float xy[] = { 0, 0, w, 0, 0, h, w, h };
  static const float uv[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
  rd_overlay_textured(RD_OVERLAY_STRIP, tex, xy, uv, 4, 0, 0, 1);
  static const float arrow[] = { 0,0, 3,21, 8,12, 0,0, 8,12, 18,12 };
  unsigned pos = cursor;
  float left = (pos & 65535) * w / WIDTH, top = (pos >> 16) * h / HEIGHT, scale = h / HEIGHT;
  rd_overlay_solid(RD_OVERLAY_TRIANGLES, arrow, 6, left, top, scale, .06f, .06f, .06f, 1);
  rd_overlay_solid(RD_OVERLAY_TRIANGLES, arrow, 6, left+2*scale, top+3*scale, .61f*scale, 1, .97f, .85f, 1);
  rd_overlay_end();
  return 0;
}
#else
int nier_view_touch(int down, float x, float y) { (void)down; (void)x; (void)y; return 0; }
#endif
