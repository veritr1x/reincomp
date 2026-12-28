#ifndef NX_PROGRAMS_H
#define NX_PROGRAMS_H

/* Returns false only when the system requested an exit. */
int nx_prepare_programs(void (*progress)(const char *));
void *nx_cached_program_proc(const char *name, void *original);
void nx_programs_report(void);
void nx_programs_close(void);

#endif
