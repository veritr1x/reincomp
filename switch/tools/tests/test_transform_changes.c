/* cc -std=c11 -Wall -Wextra -Werror switch/tools/tests/test_transform_changes.c */
#include "../../source/engine/rd_transform_changes.h"
#include <assert.h>
#include <stdio.h>
static void reference(ChangeWork *work) {
  ChangeJob *job = work->job;
  ChangeSlice *slice = &job->ranges[work->batch];
  ChangeTree **list = *job->buffer + slice->start;
  uint64_t changes[32];
  ChangeNode nodes[32];
  unsigned n = 0, queued = 0;
  for (unsigned j = 0; j < slice->count; j++) {
    ChangeTree *tree = list[j];
    uint64_t pending = tree->pending & ~job->ignore;
    if (pending & job->mask) {
      for (int id = 0; id != -1; id = tree->next[id]) {
        uint64_t match = tree->bits[id] & job->mask;
        if (!match) continue;
        tree->bits[id] ^= match;
        nodes[n] = (ChangeNode){.tree = tree, .id = id};
        changes[n++] = match;
        if (n == 32) {
          job->write(job->context, work->batch, nodes, changes, 32);
          n = 0;
        }
      }
      pending &= ~job->mask;
      tree->pending = pending;
    }
    tree->queued = pending ? -2 : -1;
    if (pending) list[queued++] = tree;
  }
  if (n) job->write(job->context, work->batch, nodes, changes, n);
  slice->count = queued;
}
enum { TREES = 4, SLOTS = 263, RECS = TREES * SLOTS };
typedef struct {
  uint64_t bits[SLOTS];
  int32_t next[SLOTS];
} TestData;
typedef struct {
  ChangeJob job;
  ChangeTree all[TREES];
  TestData slots[TREES];
  ChangeTree *buffer[TREES + 4];
  ChangeTree **list;
  struct {
    int idx, tree;
    uint64_t bits;
  } trace[RECS];
  unsigned calls, seen;
  int mutate;
} TestJob;

static uint32_t randstate = 23;
static uint32_t nextval(void) { return randstate = randstate * 1664525u + 1013904223u; }
static void record_change(void *p, unsigned batch, ChangeNode *nodes, uint64_t *bits, unsigned n) {
  TestJob *b = p;
  assert(n && n <= 32 && b->seen + n <= RECS && batch);
  ++b->calls;
  for (unsigned i = 0; i < n; i++) {
    int k = (int)(nodes[i].tree - b->all);
    b->trace[b->seen].tree = k;
    b->trace[b->seen].idx = nodes[i].id;
    b->trace[b->seen].bits = bits[i];
    b->seen++;
  }
  if (b->mutate && n == 32) {
    int pos = nodes[31].id;
    int other = nodes[31].tree->next[pos];
    if (other >= 0) nodes[31].tree->bits[other] ^= b->job.mask;
  }
}
static void test_fix(TestJob *b) {
  b->job.context = b;
  b->job.write = record_change;
  for (int i = 0; i < TREES; i++) {
    b->buffer[i + 2] = b->all + i;
    b->all[i].bits = b->slots[i].bits;
    b->all[i].next = b->slots[i].next;
  }
  b->list = b->buffer;
  b->job.buffer = &b->list;
}
static int run_change_tests(void (*ref)(ChangeWork *)) {
  static TestJob base, target;
  unsigned visits = 0;
  for (int trial = 0; trial < 504; trial++) {
    memset(&base, 0, sizeof(base));
    unsigned batch = 1 + (nextval() % 15);
    base.mutate = trial & 1;
    uint64_t mask = UINT64_C(1) << (trial % 64);
    base.job.mask = mask | (trial % 3 ? 0 : 8);
    base.job.ignore = trial % 7 ? 16 : 0;
    base.job.ranges[batch] = (ChangeSlice){2, trial % 17 ? TREES : 0, 0};
    for (int i = 0; i < TREES; i++) {
      unsigned count = 1 + nextval() % SLOTS;
      if (trial % 9 == 0) count = 1;
      if (trial % 7 == 0) count = 32;
      ChangeTree *t = base.all + i;
      t->capacity = SLOTS;
      t->reserved = nextval();
      uint32_t order[SLOTS];
      for (int j = 0; j < SLOTS; j++) {
        order[j] = j;
        base.slots[i].next[j] = -1;
        base.slots[i].bits[j] = nextval() % 3 ? mask << 1 : 0;
        if (!(nextval() % (1 + trial % 59))) base.slots[i].bits[j] |= mask;
        if ((trial % 8) == 3) base.slots[i].bits[j] |= mask;
      }
      if (trial % 3)
        for (unsigned j = 1; j < count; j++)
          if (!(nextval() % (trial % 3 == 1 ? 1 : 37))) {
            int pos = 1 + nextval() % (SLOTS - 1);
            unsigned tmp = order[pos];
            order[pos] = order[j];
            order[j] = tmp;
          }
      for (unsigned j = 1; j < count; j++) base.slots[i].next[order[j - 1]] = order[j];
      t->pending = nextval() % 4 ? mask : 0;
      if (nextval() % 3) t->pending |= 1;
      if (trial % 3 == 0) t->pending |= 16;
      visits += count;
    }
    memcpy(&target, &base, sizeof base);
    test_fix(&base);
    test_fix(&target);
    ref(&(ChangeWork){&base.job, batch});
    collect_changes(&(ChangeWork){&target.job, batch});
    if (memcmp(base.trace, target.trace, sizeof base.trace) || base.calls != target.calls ||
        base.seen != target.seen || memcmp(base.slots, target.slots, sizeof base.slots) ||
        base.job.ranges[batch].count != target.job.ranges[batch].count)
      return trial;
    for (int i = 0; i < TREES; i++) {
      if (base.all[i].queued != target.all[i].queued || base.all[i].pending != target.all[i].pending ||
          base.buffer[i + 2] - base.all != target.buffer[i + 2] - target.all)
        return trial;
    }
  }
  printf("[hier] pass 504 fixtures %u items\n", visits);
  return -1;
}

static int seen_ids[SLOTS], nseen;
static uint64_t *active_bits;
static const int32_t *active_next;
static void on_visit(void *obj, uint32_t mode) {
  int id;
  memcpy(&id, obj, sizeof id);
  assert(mode == 1 && nseen < SLOTS);
  seen_ids[nseen++] = id;
  if (id == 4) active_bits[active_next[id]] |= 4;
}

static void test_visit(void) {
  uint8_t payload[SLOTS][16] = {{0}};
  uint8_t *objects[SLOTS];
  uintptr_t types[3] = {0, 1, 2};
  uint64_t flags[SLOTS];
  const uint32_t other = 6;
  int32_t next[SLOTS];
  ChangeTree tree = {.capacity = SLOTS, .next = next, .bits = flags, .objects = objects};
  for (int i = 0; i < SLOTS; ++i) {
    objects[i] = payload[i];
    memcpy(objects[i], &i, sizeof i);
    uint32_t kind = (i == 16) ? 1u << 21 : 0;
    memcpy(objects[i] + 12, &kind, sizeof kind);
    next[i] = i + 1;
    flags[i] = 64;
  }
  next[SLOTS - 1] = -1;
  next[40] = 101;
  next[124] = 41;
  next[100] = 125;
  active_bits = flags;
  active_next = next;
  unity_visit = on_visit;
  flags[0] |= 4;
  flags[4] |= 4;
  flags[16] |= 4;
  flags[41] |= 4;
  flags[123] |= 4;
  flags[124] |= 4;
  flags[SLOTS - 1] |= 4;
  assert(skip_clean(&tree, 17, 4, 9) == 25);
  assert(skip_clean(&tree, 17, 4, 8) == 17);
  visit_changes(&tree, 1, 64, 4, 1, (const uint8_t *)types, 1, &other);
  assert(nseen == 4 && seen_ids[0] == 4 && seen_ids[1] == 5 && seen_ids[2] == 123 &&
         seen_ids[3] == 124);
  assert(flags[0] == 68 && flags[4] == 0 && flags[5] == 0 && flags[16] == 0);
  assert(flags[123] == 0 && flags[124] == 0 && flags[41] == 68 && flags[SLOTS - 1] == 68);
  visit_changes(&tree, 41, SLOTS - 65, 4, 1, (const uint8_t *)types, 1, &other);
  assert(nseen == 6 && seen_ids[4] == 41 && seen_ids[5] == SLOTS - 1);
}

int main(void) {
  int trial = run_change_tests(reference);
  if (trial >= 0) return fprintf(stderr, "failed trial %d\n", trial), 1;
  test_visit();
  return 0;
}
