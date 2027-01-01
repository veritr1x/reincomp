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

#ifdef NIER_STANDALONE
#include "nx_pods.h"
#ifndef NIER_EMU
#define NATIVE_APPLET
#endif
#endif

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
#ifndef NATIVE_APPLET
static Thread worker;
static int running;
static atomic_int active, finished;
typedef struct {
  int planar;
  unsigned char pixels[];
} WebFrame;
static _Atomic(WebFrame *) pending, spare;
static atomic_uint revision;
static atomic_uint_fast64_t opened;
static atomic_uint cursor;
static struct sockaddr_in server;
static char hello[sizeof("NXUI2 ") + 32];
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

#endif
#ifdef NIER_STANDALONE
/* Unity's notices and summon tables use the in-game page rectangle. The Bunker UI runs
 * in the system browser, or in a Chromium view on the emulator. */
static Mutex page_lock;
static CondVar browser_ready;
static char request_path[512];
static unsigned request_id;
typedef struct {
  unsigned id;
  int rows;
  unsigned char rgba[];
} BrowserImage;
static _Atomic(BrowserImage *) game_frame;

void nier_page_request(unsigned id, const char *path) {
  mutexLock(&page_lock);
  request_id = id;
  snprintf(request_path, sizeof request_path, "%s", path);
  condvarWakeOne(&browser_ready);
  mutexUnlock(&page_lock);
}

long nier_view_exchange(int op, unsigned session, void *buffer, long length) {
  if (op == 0) {
    if (!buffer || length < (long)(4 + sizeof request_path)) return -22;
    unsigned char *dst = buffer;
    mutexLock(&page_lock);
    while (!request_id) condvarWait(&browser_ready, &page_lock);
    memcpy(dst, &request_id, sizeof request_id);
    memcpy(dst + 4, request_path, sizeof request_path);
    request_id = 0;
    mutexUnlock(&page_lock);
    return 4;
  }
  if (op == 4 || op == 5 || op == 6) {
    BrowserImage *frame = NULL;
    int notice = op == 4 && length == WIDTH * HEIGHT * 4;
    int details = op != 4 && length >= DETAILS_H * DETAILS_W * 4 &&
                  length <= DETAILS_MAX_ROWS * DETAILS_W * 4 && length % (DETAILS_W * 4) == 0;
    int rows = details ? (int)(length / (DETAILS_W * 4)) : 0;
    if (buffer && (notice || details)) frame = malloc(sizeof *frame + (size_t)length);
    if (frame) {
      frame->id = session;
      frame->rows = rows;
      memcpy(frame->rgba, buffer, length);
      free(atomic_exchange(&game_frame, frame));
    }
    if (op != 6 || frame) nier_page_loaded(session, frame != NULL, rows, op == 6);
    return 0;
  }
  return nx_pods_exchange(op, session, buffer, length);
}
#endif

#ifdef NATIVE_APPLET
/* The system web applet owns presentation and touch input until exit. */
static int closed;
int nier_view_open(void) {
  closed = nx_pods_open();
  return closed;
}
int nier_view_pad(uint64_t held, float dx, float dy, float scroll) {
  (void)dx; (void)dy;
  if (!closed) return nier_page_scroll(held, scroll) ? VIEW_ACTIVE : VIEW_OFF;
  closed = 0;
  return VIEW_CLOSED;
}
int nier_view_touch(int down, float x, float y) {
  return closed || nier_page_touch(down, x, y);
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
  uint64_t end = now_ms() + 45000;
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

/* Decode directly into one upload. Chromium normally supplies JPEG 4:2:0.
 * The other encodings use the regular RGBA path. Keep switching formats
 * safe even if the next request comes from a different browser build. */
static WebFrame *decode_frame(tjhandle decoder, unsigned char *encoded, unsigned size,
                              int subsample, int colorspace) {
  int planar = 0;
#ifdef NIER_EMU
  planar = subsample == TJSAMP_420 && colorspace == TJCS_YCbCr;
#else
  (void)subsample;
  (void)colorspace;
#endif
  WebFrame *image = atomic_exchange(&spare, NULL);
  if (image && image->planar != planar) {
    free(image);
    image = NULL;
  }
  if (!image) {
    image = malloc(sizeof *image + WIDTH * HEIGHT * (planar ? 3 : 8) / 2);
    if (!image) return NULL;
    image->planar = planar;
  }
  int rc;
  if (planar) {
    unsigned char *luma = image->pixels, *u = luma + WIDTH * HEIGHT;
    unsigned char *planes[] = { luma, u, u + WIDTH / 2 };
    int strides[] = { WIDTH, WIDTH, WIDTH };
    rc = tjDecompressToYUVPlanes(decoder, encoded, size, planes, WIDTH, strides, HEIGHT, TJFLAG_FASTDCT);
  } else {
    rc = tjDecompress2(decoder, encoded, size, image->pixels, WIDTH, 0, HEIGHT,
                       TJPF_RGBA, TJFLAG_FASTDCT | TJFLAG_FASTUPSAMPLE);
  }
  if (rc) { free(image); return NULL; }
  return image;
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
  int first = 1, requested = 0;
  while (active && decoder && encoded) {
    uint32_t size;
    if (!requested && !send_input(fd, 1)) break;
    requested = 0;
    if (!transfer(fd, &size, sizeof size, 0)) break;
    responses++;
    size = ntohl(size);
    if (size == UINT32_MAX) { result = VIEW_CLOSED; break; }
    if (!size && !first) continue;
    if (!size || size > MAX_IMAGE || !transfer(fd, encoded, size, 0)) break;
    uint64_t received = now_ms();
    /* Keep one frame in flight while decoding the previous reply. Input
     * edges are still sent independently and zero-length replies do not
     * consume a buffer. Never let a queue of replies form on the socket. */
    if (!send_input(fd, 1)) break;
    requested = 1;
    int w, h, subsample, colorspace;
    if (tjDecompressHeader3(decoder, encoded, size, &w, &h, &subsample, &colorspace) ||
        w != WIDTH || h != HEIGHT) break;
    WebFrame *image = decode_frame(decoder, encoded, size, subsample, colorspace);
    if (!image) break;
    free(atomic_exchange(&pending, image));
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

int nier_view_open(void) {
  if (running) return 1;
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
#ifdef NIER_STANDALONE
  if (server.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) return 0;
#endif
  server.sin_port = htons((uint16_t)port);
  snprintf(hello, sizeof hello, "NXUI2 %s", token);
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
  mutexUnlock(&input.lock);
}

static float axis(float v) { return fabsf(v) < .18f ? 0.f : v * fabsf(v); }
static float clamp(float v, int limit) { return fminf(fmaxf(v, 0.f), (float)(limit - 1)); }

int nier_view_pad(uint64_t held, float dx, float dy, float scroll) {
#ifdef NIER_STANDALONE
  if (!running && nier_page_scroll(held, scroll)) return VIEW_ACTIVE;
#endif
  if (!running) return VIEW_OFF;
  int result = finished;
  if (result) {
    threadWaitForExit(&worker);
    threadClose(&worker);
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
    active = 0;
    debugPrintf("[bunker] view closed\n");
    return VIEW_CLOSED;
  }
  uint64_t now = now_ms();
  float dt = fminf((float)(now - tick), 50.f);
  tick = now;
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
#ifdef NIER_STANDALONE
    if (!wait_release && nier_page_touch(down, tx, ty)) return 1;
#endif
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

#endif

/* Only the GL thread uploads frames. Unity may leave a pixel unpack buffer
 * or a subimage layout bound. Restore both after the upload. */
static void upload(GLuint *tex, unsigned char *pixels_in, int planar, int width, int height) {
  GLenum format = planar ? GL_RED : GL_RGBA;
  if (planar) height += height / 2;
  GLint filter = planar ? GL_NEAREST : GL_LINEAR;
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
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, planar ? GL_R8 : GL_RGBA8, width, height, 0, format, GL_UNSIGNED_BYTE, pixels_in);
  } else {
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, format, GL_UNSIGNED_BYTE, pixels_in);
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
  static BrowserImage *document;
  static int uploaded;
  BrowserImage *ready = atomic_exchange(&game_frame, NULL);
  if (ready) {
    free(document);
    document = ready;
    uploaded = -1;
    if (tex) { glDeleteTextures(1, &tex); tex = 0; }
  }
  if (!document) return;
  int left, top, w, h, offset;
  int shown = nier_page_bounds(document->id, &left, &top, &w, &h, &offset);
  if (shown < 0) {
    free(document);
    document = NULL;
    if (tex) { glDeleteTextures(1, &tex); tex = 0; }
    return;
  }
  if (!shown || screen_width <= 0 || screen_height <= 0) return;
  /* Keep one viewport on the GPU, even for the longer event prize lists. */
  int rows = document->rows;
  if (uploaded != offset) {
    int width = rows ? DETAILS_W : WIDTH, height = rows ? DETAILS_H : HEIGHT;
    if (offset < 0 || offset + height > (rows ? rows : HEIGHT)) return;
    upload(&tex, document->rgba + offset * width * 4, 0, width, height);
    uploaded = offset;
  }
  if (!rd_overlay_begin(screen_width, screen_height)) return;
  float xy[] = {left,top,left+w,top,left,top+h,left+w,top+h};
  static const float uv[] = {0,0,1,0,0,1,1,1};
  rd_overlay_textured(RD_OVERLAY_STRIP, tex, xy, uv, 4, 0, 0, 1);
  if (rows > DETAILS_H) {
    float size = fmaxf(14.f, h * DETAILS_H / (float)rows);
    float thumb[] = {0,0,5,0,0,size,5,size};
    rd_overlay_solid(RD_OVERLAY_STRIP, thumb, 4, left+w-7, top+(h-size)*offset/(rows-DETAILS_H),
                     1, .28f, .27f, .22f, .8f);
  }
  rd_overlay_end();
}
#endif

int nier_view_draw(void) {
#ifdef NATIVE_APPLET
  draw_game_page();
  return 0;
#else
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
  static int planar;
  WebFrame *image = atomic_exchange(&pending, NULL);
  if (image) {
    int first = !tex;
    if (tex && image->planar != planar) { glDeleteTextures(1, &tex); tex = 0; }
    planar = image->planar;
    upload(&tex, image->pixels, planar, WIDTH, HEIGHT);
    free(atomic_exchange(&spare, image));
    if (first) debugPrintf("[bunker] first Overview frame in %llu ms\n",
                           (unsigned long long)(now_ms() - opened));
  }
  if (!tex) return 1;
  if (!rd_overlay_begin(screen_width, screen_height)) return 0;
  float w = (float)screen_width, h = (float)screen_height;
  float xy[] = { 0, 0, w, 0, 0, h, w, h };
  static const float uv[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
#ifdef NIER_EMU
  if (planar) rd_overlay_yuv420(tex, xy, uv);
  else
#endif
    rd_overlay_textured(RD_OVERLAY_STRIP, tex, xy, uv, 4, 0, 0, 1);
  static const float arrow[] = { 0,0, 3,21, 8,12, 0,0, 8,12, 18,12 };
  unsigned pos = cursor;
  float left = (pos & 65535) * w / WIDTH, top = (pos >> 16) * h / HEIGHT, scale = h / HEIGHT;
  rd_overlay_solid(RD_OVERLAY_TRIANGLES, arrow, 6, left, top, scale, .06f, .06f, .06f, 1);
  rd_overlay_solid(RD_OVERLAY_TRIANGLES, arrow, 6, left+2*scale, top+3*scale, .61f*scale, 1, .97f, .85f, 1);
  rd_overlay_end();
  return 0;
#endif
}
#else
int nier_view_touch(int down, float x, float y) { (void)down; (void)x; (void)y; return 0; }
#endif
