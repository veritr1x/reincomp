/* Transform change notifications in the two supported Unity players.
 * A job owns a disjoint slice of hierarchies. The hierarchy links determine
 * the order of callbacks, including moves across gaps in the arrays. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
  uint64_t private0[2];
  uint32_t capacity, reserved;
  uint64_t private1[3];
  uint8_t **objects;
  int32_t queued;
  uint32_t private2;
  uint64_t pending;
  uint64_t *bits;
  uint64_t private3[4];
  const int32_t *next;
} ChangeTree;
typedef struct {
  ChangeTree *tree;
  int32_t id;
  int32_t pad;
} ChangeNode;
typedef void (*ChangeSink)(void *, unsigned, ChangeNode *, uint64_t *, unsigned);
typedef struct {
  uint64_t start, count, private0;
} ChangeSlice;
typedef struct {
  uint64_t private0;
  uint64_t mask;
  ChangeTree ***buffer;
  ChangeSlice ranges[16];
  uint64_t private1;
  void *context;
  ChangeSink write;
  uint64_t ignore;
} ChangeJob;
typedef struct {
  ChangeJob *job;
  uint32_t batch;
} ChangeWork;
_Static_assert(offsetof(ChangeTree, capacity) == 16 && offsetof(ChangeTree, objects) == 48 &&
                   offsetof(ChangeTree, queued) == 56 && offsetof(ChangeTree, bits) == 72 &&
                   offsetof(ChangeTree, next) == 112 && offsetof(ChangeJob, context) == 416 &&
                   offsetof(ChangeJob, ignore) == 432 && sizeof(ChangeNode) == 16,
               "Transform job layout");

/* 128-bit GCC/Clang vectors allow the same code to be tested on the host.
 * The links are initialized up to capacity, including any unoccupied slots.
 * Skip only complete runs of eight live nodes with no matching change.
 * Stop at jumps, dirty nodes, the subtree end and the end of the array.
 * A callback may change the next link, so never look past such a call. */
typedef uint32_t ChangeIds __attribute__((vector_size(16)));
typedef uint64_t ChangeFlags __attribute__((vector_size(16)));

static inline int32_t skip_clean(const ChangeTree *tree, int32_t id, uint64_t mask, uint32_t left) {
  if (tree->capacity < 9 || tree->capacity > INT32_MAX) return id;
  const ChangeFlags check = {mask, mask};
  const ChangeIds low = {1, 2, 3, 4}, high = {5, 6, 7, 8};
  while (left > 8 && id >= 0 && (uint32_t)id + 8 < tree->capacity) {
    const uint32_t pos = (uint32_t)id;
    const ChangeIds start = {pos, pos, pos, pos};
    ChangeIds a, b;
    memcpy(&a, tree->next + id, sizeof a);
    memcpy(&b, tree->next + id + 4, sizeof b);
    const ChangeIds gap = (a ^ (start + low)) | (b ^ (start + high));
    ChangeFlags f[4];
    memcpy(f, tree->bits + id, sizeof f);
    const ChangeFlags dirty = ((f[0] | f[1]) | (f[2] | f[3])) & check;
    const ChangeFlags stop = dirty | (ChangeFlags)gap;
    if (stop[0] | stop[1]) break;
    id += 8;
    left -= 8;
  }
  return id;
}

static void collect_changes(ChangeWork *work) {
  ChangeJob *job = work->job;
  unsigned batch = work->batch;
  ChangeSlice *slice = job->ranges + batch;
  const uint64_t mask = job->mask;
  ChangeNode nodes[32];
  uint64_t changes[32];
  const uint32_t start = (uint32_t)slice->start;
  const uint32_t end = start + (uint32_t)slice->count;
  if (start >= end) {
    slice->count = 0;
    return;
  }
  ChangeTree **buffer = *job->buffer;
  uint32_t kept = 0, used = 0;
  for (uint32_t i = start; i < end; ++i) {
    ChangeTree *tree = buffer[i];
    /* Remove stale bits when a tree is visited. Other subscribers keep
     * their notifications, including changes outside this batch's mask. */
    uint64_t pending = tree->pending & ~job->ignore;
    if (pending & mask) {
      int32_t id = 0;
      for (;;) {
        id = skip_clean(tree, id, mask, UINT32_MAX);
        uint64_t bits = tree->bits[id];
        if (bits & mask) {
          tree->bits[id] = bits & ~mask;
          nodes[used] = (ChangeNode){tree, id, 0};
          changes[used++] = bits & mask;
          if (used == 32) {
            job->write(job->context, batch, nodes, changes, used);
            used = 0;
          }
        }
        id = tree->next[id];
        if (id == -1) break;
      }
      pending &= ~mask;
      tree->pending = pending;
    }
    if (pending) {
      tree->queued = -2;
      buffer[start + kept++] = tree;
    } else {
      tree->queued = -1;
    }
  }
  if (used) job->write(job->context, batch, nodes, changes, used);
  slice->count = kept;
}

typedef void (*VisitChanged)(void *, uint32_t);
static VisitChanged unity_visit;

static void visit_changes(ChangeTree *tree, int32_t id, uint32_t left, uint64_t mask, uint32_t mode,
                          const uint8_t *types, uintptr_t marker, const uint32_t *other) {
  while (left) {
    if (left > 8) {
      int32_t end = skip_clean(tree, id, mask, left);
      left -= (uint32_t)end - (uint32_t)id;
      id = end;
    }
    uint64_t bits = tree->bits[id];
    if (bits & mask) {
      tree->bits[id] = bits & ~mask & ~(UINT64_C(1) << (*other & 63));
      uint8_t *obj = tree->objects[id];
      uint32_t tag;
      uintptr_t type;
      memcpy(&tag, obj + 12, sizeof tag);
      memcpy(&type, types + ((tag >> 18) & 0x3ff8) + 8, sizeof type);
      if (type == marker) unity_visit(obj, mode);
    }
    id = tree->next[id];
    left--;
  }
}
