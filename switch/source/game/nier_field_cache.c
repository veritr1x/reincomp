/* Pre-batched static field geometry. The original Octo cache stays untouched.
 * See tools/field_cache.py and player/native/desktop-bundles.h. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "nier_field_cache.h"
#include "rd_game.h"
#include "rd_il2cpp.h"
#include "util.h"

#ifdef NIER_STANDALONE
#define CACHE_DIR RD_GAME_HOME_DIR "/field-cache/automatic/"
#else
#define CACHE_DIR RD_GAME_HOME_DIR "/field-cache/"
#endif
#define MAX_FIELDS 512
typedef struct {
  char id[33];
  unsigned source_crc, length, crc;
} Field;
static Field fields[MAX_FIELDS];
static unsigned field_count;
static void *(*load_stream)(void *, uint32_t, uint32_t);

static void *reference(void *object, void *type, const char *name) {
  void *field = g_il2cpp.class_get_field_from_name(type, name);
  if (!field) return NULL;
  void *value;
  memcpy(&value, (char *)object + g_il2cpp.field_get_offset(field), sizeof value);
  return value;
}

/* Same stream and FileStream fields as the desktop player. */
static const Field *match(void *stream, uint32_t crc) {
  if (!stream) return NULL;
  void *type = g_il2cpp.object_get_class(stream);
  if (strcmp(g_il2cpp.class_get_name(type), "MaskedHeaderStream")) return NULL;
  void *source = reference(stream, type, "_baseStream");
  if (!source) return NULL;
  type = g_il2cpp.object_get_class(source);
  if (strcmp(g_il2cpp.class_get_name(type), "FileStream")) return NULL;
  void *path = reference(source, type, "name");
  if (!path) return NULL;
  int n = g_il2cpp.string_length(path);
  if (n < 33) return NULL;
  const uint16_t *leaf = g_il2cpp.string_chars(path) + n - 32;
  if (leaf[-1] != '/') return NULL;
  char id[33] = {0};
  for (int i = 0; i < 32; i++) {
    if (leaf[i] > 127) return NULL;
    id[i] = (char)leaf[i];
  }
  for (unsigned i = 0; i < field_count; i++)
    if (!strcmp(fields[i].id, id) && (!crc || crc == fields[i].source_crc)) return &fields[i];
  return NULL;
}

static void *load_field(void *stream, uint32_t crc, uint32_t buffer) {
  const Field *entry = match(stream, crc);
  if (entry) {
    void *(*load_file)(void *, uint32_t, uint64_t) =
        g_il2cpp.resolve_icall("UnityEngine.AssetBundle::LoadFromFileAsync_Internal");
    char path[128];
    snprintf(path, sizeof path, "sdmc:" CACHE_DIR "%s.unity3d", entry->id);
    struct stat info;
    if (load_file && !stat(path, &info) && info.st_size == entry->length) {
      void *name = g_il2cpp.string_new(path + sizeof("sdmc:") - 1);
      void *request = name ? load_file(name, entry->crc, 0) : NULL;
      if (request) {
        debugPrintf("[field] prepared scene %.8s (%u bytes)\n", entry->id, entry->length);
        return request;
      }
    }
    debugPrintf("[field] cache miss for %.8s, using original\n", entry->id);
  }
  return load_stream(stream, crc, buffer);
}

const rd_icall_override *nier_field_cache_icalls(void) {
  static const rd_icall_override calls[] = {
    { "UnityEngine.AssetBundle::LoadFromStreamAsyncInternal", load_field, (void **)&load_stream },
    { NULL, NULL, NULL }
  };
  static int checked;
  if (!checked) {
    checked = 1;
#ifdef NIER_EMU
    FILE *original = fopen("sdmc:" RD_GAME_HOME_DIR "/original-fields", "rb");
    if (original) {
      fclose(original);
      debugPrintf("[field] using original scenes for comparison\n");
      return NULL;
    }
#endif
    FILE *file = fopen("sdmc:" CACHE_DIR "index-v1.txt", "rb");
    if (file) {
      char line[128];
      while (field_count < MAX_FIELDS && fgets(line, sizeof line, file)) {
        Field *f = &fields[field_count];
        if (sscanf(line, "%32[0-9a-f] %8x %u %8x", f->id, &f->source_crc, &f->length, &f->crc) == 4 &&
            strlen(f->id) == 32 && f->length && f->crc) field_count++;
      }
      fclose(file);
      debugPrintf("[field] %u prepared scene(s)\n", field_count);
    }
  }
  return field_count ? calls : NULL;
}
