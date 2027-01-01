/* Build with and without -DNIER_EMU. No console SDK headers required. */
#include <assert.h>
#include <stdio.h>
#include "../../source/loader/rd_log.h"

int main(void) {
#ifdef NIER_EMU
  int launcher = 1;
#else
  int launcher = 0;
#endif
  const char *ready = "[boot] frame 120 rendered\n";
  const char *worker = "[thread] 70 Job.Worker 0\n";
  assert(rd_log_wanted(RD_LOG_MINIMAL, ready) == launcher);
  assert(rd_log_wanted(RD_LOG_MINIMAL, worker) == launcher);
  assert(rd_log_wanted(RD_LOG_FULL, ready));
  assert(rd_log_wanted(RD_LOG_FULL, worker));
  assert(rd_log_wanted(RD_LOG_MINIMAL, "[boot] === nier_nx start (jp)"));
  assert(rd_log_wanted(RD_LOG_MINIMAL, "[crash]"));
  assert(rd_log_wanted(RD_LOG_MINIMAL, "[update] installed"));
  assert(!rd_log_wanted(RD_LOG_MINIMAL, "[boot] frame 1200 rendered\n"));
  assert(!rd_log_wanted(RD_LOG_MINIMAL, "[present] n=121"));
  assert(!rd_log_wanted(RD_LOG_MINIMAL, "[rpc] example"));
  assert(!rd_log_wanted(RD_LOG_MINIMAL, NULL));
  assert(!rd_log_urgent(ready) && !rd_log_urgent(worker));
  printf("Default logging passed (%s).\n", launcher ? "emulator" : "console");
  return 0;
}
