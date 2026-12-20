/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_PROGRAM_H
#define CPM3X_PROGRAM_H
#include "cpm3x.h"
int cpm_program_execute(void *, const cpm_context *, const char *, int,
                        const char *const *, int *);
/* Returns only when no native program owns the current libc context. */
int cpm_program_try_exit(int);
int cpm_program_pid(void);
/* Native trusted-flat processes. Spawn retains a job until wait reaps it. */
int cpm_program_spawn(const cpm_context *, const char *, int,
                      const char *const *, int *);
int cpm_program_wait(int, int *);
int cpm_program_kill(int, int);
void cpm_program_dispatch(void);
int cpm_program_terminal_signal(int);
int cpm_program_exec(const char *, char *const[], char *const[]);
#endif
