/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE 1
#include "cpm3x_fd.h"
#include "cpm3x_identity.h"
#include "cpm3x_image.h"
#include "cpm3x_newlib.h"
#include "cpm3x_posix.h"
#include "cpm3x_program.h"
#include "cpm3x_task.h"
#include "cpm3x_tty.h"
#include <signal.h>
#undef sigemptyset
#undef sigfillset
#undef sigaddset
#undef sigdelset
#undef sigismember
#include <fnmatch.h>
#include <poll.h>
#include <pwd.h>
#include <spawn.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
extern char **environ;
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <malloc.h>
#include <reent.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
typedef struct allocation {
  struct allocation *next;
  void *pointer;
} allocation;
typedef struct program {
  struct program *next;
  cpm_scheduler *scheduler;
  cpm_process *process;
  cpm_thread *thread;
  cpm_context *context;
  cpm_image image, replacement;
  char **environment, **visible_environment, **next_argv, **next_environment;
  int next_argc;
  int option_index, option_errors;
  char *option_argument;
  jmp_buf done;
  allocation *allocations;
  char **argv;
  int argc, status, pid, parent, terminated, stopped;
  sigset_t pending, mask;
  unsigned deliveries;
  struct sigaction actions[NSIG];
} program;
static program *active, *programs;
static cpm_context *allocator;
static int next_pid = 2;
static program *current(void) {
  return active && cpm_newlib_context() == active->context ? active : NULL;
}
pid_t getppid(void) {
  program *p = current();
  return p ? p->parent : 0;
}
int cpm_program_pid(void) {
  program *p = current();
  return p ? p->pid : 1;
}
int cpm_program_try_exit(int status) {
  program *p = current();
  if (!p)
    return 0;
  p->status = (status & 255) << 8;
  longjmp(p->done, 1);
}
static void finish(int status) {

  (void)fflush(NULL);
  (void)cpm_program_try_exit(status);
  for (;;) {
  }
}
static int own(void *pointer) {
  program *p = current();
  allocation *item;
  if (!pointer || !p)
    return 1;
  item = malloc(sizeof(*item));
  if (!item)
    return 0;
  *item = (allocation){p->allocations, pointer};
  p->allocations = item;
  return 1;
}
static void *user_malloc(size_t size) {
  void *p = malloc(size);
  if (!own(p)) {
    free(p);
    errno = ENOMEM;
    return NULL;
  }
  return p;
}
static void user_free(void *pointer) {
  program *p = current();
  if (p) {
    allocation **slot = &p->allocations;
    while (*slot && (*slot)->pointer != pointer)
      slot = &(*slot)->next;
    if (*slot) {
      allocation *item = *slot;
      *slot = item->next;
      free(item);
    }
  }
  free(pointer);
}
static void *user_realloc(void *pointer, size_t size) {
  program *p = current();
  allocation *item = NULL;
  if (p)
    for (item = p->allocations; item && item->pointer != pointer;
         item = item->next) {
    }
  if (!size) {
    user_free(pointer);
    return NULL;
  }
  allocation *added = NULL;
  if (p && !item) {
    added = malloc(sizeof(*added));
    if (!added) {
      errno = ENOMEM;
      return NULL;
    }
  }
  void *result = realloc(pointer, size);
  if (!result) {
    free(added);
    return NULL;
  }
  if (item)
    item->pointer = result;
  else if (added) {
    *added = (allocation){p->allocations, result};
    p->allocations = added;
  }

  return result;
}
static char *user_strdup(const char *text) {
  size_t n = strlen(text) + 1;
  char *p = user_malloc(n);
  if (p)
    memcpy(p, text, n);
  return p;
}
static char *user_getcwd(char *buffer, size_t size) {
  char *result = getcwd(buffer, size);
  if (!buffer && result && !own(result)) {
    free(result);
    errno = ENOMEM;
    return NULL;
  }
  return result;
}
static int user_vasprintf(char **out, const char *format, va_list args) {
  va_list copy;
  int n;
  char *p;
  va_copy(copy, args);
  n = vsnprintf(NULL, 0, format, copy);
  va_end(copy);
  if (n < 0)
    return n;
  p = user_malloc((size_t)n + 1);
  if (!p) {
    *out = NULL;
    return -1;
  }
  n = vsnprintf(p, (size_t)n + 1, format, args);
  *out = p;
  return n;
}
static void (*user_signal(int, void (*)(int)))(int);
static int user_raise(int);
static int user_putenv(char *entry) {
  char **next;
  size_t count = 0, name;
  if (!entry || !strchr(entry, '=')) {
    errno = EINVAL;
    return -1;
  }
  name = (size_t)(strchr(entry, '=') - entry);
  if (!name) {
    errno = EINVAL;
    return -1;
  }
  while (environ && environ[count])
    ++count;
  if (count > SIZE_MAX / sizeof(*next) - 2) {
    errno = ENOMEM;
    return -1;
  }
  next = user_malloc((count + 2) * sizeof(*next));
  if (!next)
    return -1;
  size_t used = 0;
  for (size_t i = 0; i < count; ++i)
    if (strncmp(environ[i], entry, name) || environ[i][name] != '=')
      next[used++] = environ[i];
  next[used++] = entry;
  next[used] = NULL;
  environ = next;
  return 0;
}
static int user_clearenv(void) {
  environ = NULL;
  return 0;
}
static int user_setenv(const char *name, const char *value, int replace) {
  char *entry;
  size_t n, v;
  if (!name || !*name || strchr(name, '=') || !value) {
    errno = EINVAL;
    return -1;
  }
  if (!replace && getenv(name))
    return 0;
  n = strlen(name);
  v = strlen(value);
  if (n > SIZE_MAX - v - 2) {
    errno = ENOMEM;
    return -1;
  }
  entry = user_malloc(n + v + 2);
  if (!entry)
    return -1;
  memcpy(entry, name, n);
  entry[n] = '=';
  memcpy(entry + n + 1, value, v + 1);
  if (user_putenv(entry)) {
    user_free(entry);
    return -1;
  }
  return 0;
}
static int user_unsetenv(const char *name) {
  size_t count = 0, n, out = 0;
  char **next;
  if (!name || !*name || strchr(name, '=')) {
    errno = EINVAL;
    return -1;
  }
  if (!environ)
    return 0;
  n = strlen(name);
  while (environ[count])
    ++count;
  next = user_malloc((count + 1) * sizeof(*next));
  if (!next)
    return -1;
  for (size_t i = 0; i < count; ++i)
    if (strncmp(environ[i], name, n) || environ[i][n] != '=')
      next[out++] = environ[i];
  next[out] = NULL;
  environ = next;
  return 0;
}

typedef struct {
  const char *name;
  uintptr_t address;
} exported;
#define EXPORT(name) {#name, (uintptr_t)&name}
static const exported exports[] = {
#include "program_exports.inc"
    EXPORT(uname),
    EXPORT(getrlimit),
    EXPORT(setrlimit),
    EXPORT(fnmatch),
    EXPORT(getpwnam),
    EXPORT(sysconf),
    EXPORT(getppid),
    EXPORT(getuid),
    EXPORT(getgid),
    EXPORT(geteuid),
    EXPORT(getegid),
    EXPORT(getgroups),
    EXPORT(chdir),
    EXPORT(gettimeofday),
    EXPORT(fstat),
    EXPORT(pipe),
    EXPORT(poll),
    EXPORT(fork),
    EXPORT(sigsuspend),
    EXPORT(times),
    EXPORT(umask),
    EXPORT(setjmp),
    EXPORT(longjmp),
    EXPORT(bsearch),
    EXPORT(dprintf),
    EXPORT(fprintf),
    EXPORT(vfprintf),
    EXPORT(vprintf),
    EXPORT(putc_unlocked),
    EXPORT(sprintf),
    EXPORT(mempcpy),
    EXPORT(stpncpy),
    EXPORT(strcspn),
    EXPORT(strncpy),
    EXPORT(strpbrk),
    EXPORT(strsignal),
    EXPORT(strtok_r),
    EXPORT(strcasecmp),
    EXPORT(strncasecmp),
    {"putenv", (uintptr_t)&user_putenv},
    {"clearenv", (uintptr_t)&user_clearenv},
    {"setenv", (uintptr_t)&user_setenv},
    {"unsetenv", (uintptr_t)&user_unsetenv},
    EXPORT(sigaction),
    EXPORT(sigprocmask),
    EXPORT(sigpending),
    EXPORT(sigemptyset),
    EXPORT(sigfillset),
    EXPORT(sigaddset),
    EXPORT(sigdelset),
    EXPORT(sigismember),
    EXPORT(memcmp),
    EXPORT(snprintf),
    EXPORT(atoi),
    EXPORT(dup2),
    EXPORT(ioctl),
    EXPORT(tcgetattr),
    EXPORT(tcsetattr),
    EXPORT(tcflush),
    EXPORT(tcdrain),
    EXPORT(kill),
    EXPORT(getpid),
    EXPORT(execve),
    EXPORT(waitpid),
    EXPORT(getenv),
    EXPORT(environ),
    {"signal", (uintptr_t)&user_signal},
    {"raise", (uintptr_t)&user_raise},
    {"exit", (uintptr_t)&finish},
    {"_exit", (uintptr_t)&finish},
    {"malloc", (uintptr_t)&user_malloc},
    {"free", (uintptr_t)&user_free},
    {"realloc", (uintptr_t)&user_realloc},
    {"strdup", (uintptr_t)&user_strdup},
    {"getcwd", (uintptr_t)&user_getcwd},
    {"vasprintf", (uintptr_t)&user_vasprintf}};
static int resolve(void *opaque, const char *name, uintptr_t *out) {
  (void)opaque;
  for (size_t i = 0; i < sizeof(exports) / sizeof(exports[0]); ++i)
    if (!strcmp(exports[i].name, name)) {
      *out = exports[i].address;
      return CPM_OK;
    }
  printf("Native image: unresolved symbol %s\n", name);
  return CPM_NOT_FOUND;
}
static void strings_free(char **strings) { free(strings); }
static char **strings_copy_n(const char *const *source, size_t n) {
  size_t total;
  char **out, *text;
  if (n > SIZE_MAX / sizeof(*out) - 1) {
    errno = ENOMEM;
    return NULL;
  }
  total = (n + 1) * sizeof(*out);
  for (size_t i = 0; i < n; ++i) {
    size_t bytes = strlen(source[i]) + 1;
    if (bytes > SIZE_MAX - total) {
      errno = ENOMEM;
      return NULL;
    }
    total += bytes;
  }
  out = malloc(total);
  if (!out)
    return NULL;
  text = (char *)(out + n + 1);
  for (size_t i = 0; i < n; ++i) {
    size_t bytes = strlen(source[i]) + 1;
    out[i] = text;
    memcpy(text, source[i], bytes);
    text += bytes;
  }
  out[n] = NULL;
  return out;
}
static char **strings_copy(char *const *source, int *count) {
  size_t n = 0;
  if (source)
    while (source[n]) {
      if (n >= (size_t)INT_MAX) {
        errno = E2BIG;
        return NULL;
      }
      ++n;
    }
  if (count)
    *count = (int)n;
  return strings_copy_n((const char *const *)source, n);
}
static void allocations_free(program *p) {
  while (p->allocations) {
    allocation *item = p->allocations;
    p->allocations = item->next;
    free(item->pointer);
    free(item);
  }
}
static void *run(void *opaque) {
  program *p = opaque;
  int reason = setjmp(p->done);
  active = p;
  if (reason == 2) {
    /* The old instruction stream has unwound; its image can now be released. */
    allocations_free(p);
    cpm_image_destroy(&p->image);
    p->image = p->replacement;
    p->replacement = (cpm_image){0};
    strings_free(p->argv);
    strings_free(p->environment);
    p->argv = p->next_argv;
    p->argc = p->next_argc;
    p->environment = p->next_environment;
    p->visible_environment = p->environment;
    p->next_argv = p->next_environment = NULL;
    for (int sig = 1; sig < NSIG; ++sig)
      if (p->actions[sig].sa_handler != SIG_IGN)
        p->actions[sig] = (struct sigaction){0};
  }
  if (reason != 1) {
    int (*entry)(int, char **);
    memcpy(&entry, &p->image.entry, sizeof(entry));
    optind = 1;
    opterr = 1;
    optarg = NULL;
    environ = p->visible_environment;
    cpm_program_dispatch();
    p->status = (entry(p->argc, p->argv) & 255) << 8;
  }

  (void)fflush(NULL);
  allocations_free(p);

  p->terminated = 1;
  active = NULL;
  return NULL;
}
static void dispose(program *p) {
  cpm_image_destroy(&p->image);
  strings_free(p->argv);
  strings_free(p->environment);
  free(p);
}
int cpm_program_spawn(const cpm_context *parent, const char *path, int argc,
                      const char *const *argv, int *pid) {
  program *p;
  int r = CPM_OK;
  if (!parent || !path || argc < 1 || !argv || !pid)
    return CPM_INVALID;
  if (next_pid == INT_MAX)
    return CPM_RANGE;
  if (!allocator)
    allocator = (cpm_context *)parent;
  p = calloc(1, sizeof(*p));
  if (!p)
    return CPM_NOMEM;
  p->option_index = 1;
  p->option_errors = 1;
  p->argc = argc;
  p->pid = next_pid++;
  p->parent = cpm_program_pid();
  for (int i = 0; i < argc; ++i)
    if (!argv[i]) {
      free(p);
      return CPM_INVALID;
    }
  p->argv = strings_copy_n(argv, (size_t)argc);
  if (!p->argv) {
    free(p);
    return CPM_NOMEM;
  }
  if (!r) {
    p->environment = strings_copy(environ, NULL);
    p->visible_environment = p->environment;
    if (!p->environment)
      r = CPM_NOMEM;
  }
  if (!r)
    r = cpm_scheduler_create(allocator, cpm_task_arch_native(), &p->scheduler);
  if (!r)
    r = cpm_newlib_attach_scheduler(p->scheduler);
  if (!r)
    r = cpm_process_create(p->scheduler, (cpm_context *)parent,
                           parent->identity.euid, parent->identity.egid,
                           &p->process);
  if (!r) {
    p->context = cpm_process_context(p->process);
    r = cpm_identity_clone(p->context, parent);
    p->context->identity.suid = p->context->identity.euid;
    p->context->identity.sgid = p->context->identity.egid;
  }
  if (!r) {
    cpm_tty *tty = NULL;
    if (!cpm_fd_get_tty((cpm_context *)parent, 0, &tty))
      r = cpm_fd_set_tty(p->context, tty);
  }
  if (!r)
    r = cpm_image_load(p->context, path, resolve, NULL, &p->image);
  if (!r)
    r = cpm_thread_create(p->process, run, p, 131072, 5, &p->thread);
  if (r) {
    if (p->scheduler)
      (void)cpm_scheduler_destroy(p->scheduler);
    dispose(p);
    return r;
  }
  p->next = programs;
  programs = p;
  *pid = p->pid;
  return CPM_OK;
}
int cpm_program_wait(int pid, int *status) {
  program **slot = &programs, *p, *previous = active;
  int r, saved_optind = optind, saved_opterr = opterr;
  char *saved_optarg = optarg;
  char **saved_environment = environ;
  while (*slot && (*slot)->pid != pid)
    slot = &(*slot)->next;
  p = *slot;
  if (!p || p->parent != cpm_program_pid())
    return CPM_NOT_FOUND;
  active = p;
  environ = p->visible_environment;
  optind = p->option_index;
  opterr = p->option_errors;
  optarg = p->option_argument;
  r = cpm_scheduler_run(p->scheduler);

  p->visible_environment = environ;
  p->option_index = optind;
  p->option_errors = opterr;
  p->option_argument = optarg;
  active = previous;
  environ = saved_environment;
  optind = saved_optind;
  opterr = saved_opterr;
  optarg = saved_optarg;
  if (r)
    return r == CPM_BUSY ? CPM_AGAIN
                         : r; /* Suspended jobs retain image, argv and stack. */
  r = cpm_thread_join(p->scheduler, p->thread, NULL);

  if (r)
    return r;
  r = cpm_scheduler_destroy(p->scheduler);

  if (r)
    return r;
  if (status)
    *status = p->status;
  /* A nested program may have inserted another registry head. */
  slot = &programs;
  while (*slot && *slot != p)
    slot = &(*slot)->next;
  if (*slot)
    *slot = p->next;
  dispose(p);

  return CPM_OK;
}
int cpm_program_execute(void *opaque, const cpm_context *parent,
                        const char *path, int argc, const char *const *argv,
                        int *code) {
  int pid, status = 0, r;
  (void)opaque;
  if (!code)
    return CPM_INVALID;
  r = cpm_program_spawn(parent, path, argc, argv, &pid);
  if (!r)
    r = cpm_program_wait(pid, &status);
  if (!r)
    *code = (status & 127) ? 128 + (status & 127) : (status >> 8) & 255;
  return r;
}
static sigset_t bit(int sig) { return (sigset_t)1 << (sig - 1); }
static int valid_signal(int sig) { return sig > 0 && sig < NSIG; }
static sigset_t unmaskable(void) { return bit(SIGKILL) | bit(SIGSTOP); }
void cpm_program_dispatch(void) {
  program *p = current();
  if (!p)
    return;
  for (int sig = 1; sig < NSIG; ++sig) {
    sigset_t b = bit(sig), saved;
    struct sigaction action;
    if (!(p->pending & ~p->mask & b))
      continue;
    p->pending &= ~b;
    action = p->actions[sig];
    if (action.sa_handler == SIG_IGN)
      continue;
    if (action.sa_handler == SIG_DFL) {
      if (sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN ||
          sig == SIGTTOU) {
        p->stopped = sig;
        (void)cpm_thread_stop(p->scheduler);
        p->stopped = 0;
        sig = 0;
        continue;
      }
      if (sig == SIGCHLD || sig == SIGURG || sig == SIGWINCH || sig == SIGCONT)
        continue;
      p->status = sig;
      longjmp(p->done, 1);
    }
    saved = p->mask;
    p->mask |= (action.sa_mask | b) & ~unmaskable();
    ++p->deliveries;
    action.sa_handler(sig);
    p->mask = saved;
    sig = 0; /* A handler may have generated another pending signal. */
  }
}
int cpm_program_kill(int pid, int sig) {
  program *p;
  cpm_context *caller = cpm_newlib_context();
  if (pid <= 0)
    return CPM_UNSUPPORTED; /* Process groups are not implemented. */
  if (sig < 0 || sig >= NSIG)
    return CPM_INVALID;
  for (p = programs; p && p->pid != pid; p = p->next) {
  }
  if (!p || p->terminated)
    return CPM_NOT_FOUND;
  if (!caller || (caller->identity.euid &&
                  caller->identity.uid != p->context->identity.uid &&
                  caller->identity.uid != p->context->identity.suid &&
                  caller->identity.euid != p->context->identity.uid &&
                  caller->identity.euid != p->context->identity.suid))
    return CPM_PERMISSION;
  if (!sig)
    return CPM_OK;
  if (sig == SIGCONT || sig == SIGKILL) {
    (void)cpm_thread_continue(p->scheduler, p->thread);
    p->pending &= ~(bit(SIGSTOP) | bit(SIGTSTP) | bit(SIGTTIN) | bit(SIGTTOU));
  }
  if (sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU)
    p->pending &= ~bit(SIGCONT);
  if (p->actions[sig].sa_handler == SIG_IGN)
    return CPM_OK;
  p->pending |= bit(sig);
  if (!(p->mask & bit(sig)))
    (void)cpm_thread_interrupt_io(p->scheduler, p->thread);
  if (p == current())
    cpm_program_dispatch();
  return CPM_OK;
}
int sigaction(int sig, const struct sigaction *action, struct sigaction *old) {
  program *p = current();
  if (!valid_signal(sig)) {
    errno = EINVAL;
    return -1;
  }
  if (!p) {
    errno = ENOSYS;
    return -1;
  }
  if (action && (sig == SIGKILL || sig == SIGSTOP)) {
    errno = EINVAL;
    return -1;
  }
  if (action && action->sa_handler == SIG_ERR) {
    errno = EINVAL;
    return -1;
  }
  if (action && action->sa_flags) {
    errno = ENOTSUP;
    return -1;
  }
  if (old)
    *old = p->actions[sig];
  if (action) {
    p->actions[sig] = *action;
    p->actions[sig].sa_mask &= ~unmaskable();
    if (action->sa_handler == SIG_IGN)
      p->pending &= ~bit(sig);
  }
  return 0;
}
int sigprocmask(int how, const sigset_t *set, sigset_t *old) {
  program *p = current();
  if (!p) {
    errno = ENOSYS;
    return -1;
  }
  if (set && how != SIG_BLOCK && how != SIG_UNBLOCK && how != SIG_SETMASK) {
    errno = EINVAL;
    return -1;
  }
  if (old)
    *old = p->mask;
  if (set) {
    if (how == SIG_BLOCK)
      p->mask |= *set;
    else if (how == SIG_UNBLOCK)
      p->mask &= ~*set;
    else
      p->mask = *set;
    p->mask &= ~unmaskable();
    cpm_program_dispatch();
  }
  return 0;
}
int sigpending(sigset_t *set) {
  program *p = current();
  if (!set) {
    errno = EFAULT;
    return -1;
  }
  if (!p) {
    errno = ENOSYS;
    return -1;
  }
  *set = p->pending;
  return 0;
}
static void (*user_signal(int sig, void (*handler)(int)))(int) {
  struct sigaction action = {0}, old;
  action.sa_handler = handler;
  return sigaction(sig, &action, &old) ? SIG_ERR : old.sa_handler;
}
static int user_raise(int sig) {
  int r = cpm_program_kill(cpm_program_pid(), sig);
  if (r) {
    errno = r == CPM_INVALID ? EINVAL : ENOTSUP;
    return -1;
  }
  return 0;
}

int cpm_program_terminal_signal(int sig) {
  program *p = current();
  if (!p || !valid_signal(sig) || p->actions[sig].sa_handler == SIG_IGN)
    return 0;
  p->pending |= bit(sig);
  return !(p->mask & bit(sig));
}

int sigemptyset(sigset_t *set) {
  if (!set) {
    errno = EFAULT;
    return -1;
  }
  *set = 0;
  return 0;
}
int sigfillset(sigset_t *set) {
  if (!set) {
    errno = EFAULT;
    return -1;
  }
  *set = ((sigset_t)1 << (NSIG - 1)) - 1;
  return 0;
}
int sigaddset(sigset_t *set, int sig) {
  if (!set || !valid_signal(sig)) {
    errno = EINVAL;
    return -1;
  }
  *set |= bit(sig);
  return 0;
}
int sigdelset(sigset_t *set, int sig) {
  if (!set || !valid_signal(sig)) {
    errno = EINVAL;
    return -1;
  }
  *set &= ~bit(sig);
  return 0;
}
int sigismember(const sigset_t *set, int sig) {
  if (!set || !valid_signal(sig)) {
    errno = EINVAL;
    return -1;
  }
  return (*set & bit(sig)) != 0;
}

int sigsuspend(const sigset_t *mask) {
  program *p = current();
  sigset_t saved;
  unsigned delivered;
  if (!p) {
    errno = ENOSYS;
    return -1;
  }
  if (!mask) {
    errno = EFAULT;
    return -1;
  }
  saved = p->mask;
  p->mask = *mask & ~unmaskable();
  delivered = p->deliveries;
  for (;;) {
    cpm_program_dispatch();
    if (p->deliveries != delivered)
      break;
    int r = cpm_thread_wait_signal(p->scheduler);
    if (r != CPM_OK && r != CPM_INTERRUPTED) {
      p->mask = saved;
      errno = EIO;
      return -1;
    }
  }
  p->mask = saved;
  errno = EINTR;
  return -1;
}
int cpm_program_exec(const char *path, char *const argv[], char *const env[]) {
  program *p = current();
  cpm_posix_node node;
  int r, count = 0;
  char **args, **environment;
  cpm_image image = {0};
  if (!p)
    return CPM_UNSUPPORTED;
  if (!path || !argv || !argv[0])
    return CPM_INVALID;
  r = cpm_posix_lookup(p->context, path, 0, &node);
  if (r)
    return r;
  if (!node.native)
    r = CPM_ACCESS;
  else
    r = cpm_image_load(p->context, node.native, resolve, NULL, &image);
  cpm_posix_node_free(p->context, &node);
  if (r)
    return r;
  args = strings_copy(argv, &count);
  environment = strings_copy(env, NULL);
  if (!args || !environment) {
    strings_free(args);
    strings_free(environment);
    cpm_image_destroy(&image);
    return CPM_NOMEM;
  }
  (void)cpm_fd_close_exec(p->context);
  p->replacement = image;
  p->next_argv = args;
  p->next_argc = count;
  p->next_environment = environment;
  longjmp(p->done, 2);
}
pid_t waitpid(pid_t pid, int *status, int options) {
  program *p;
  int r;
  if (options & ~WNOHANG) {
    errno = ENOTSUP;
    return -1;
  }
  for (p = programs; p; p = p->next)
    if (p->parent == cpm_program_pid() && (pid == -1 || p->pid == pid))
      break;
  if (!p) {
    errno = ECHILD;
    return -1;
  }
  if (options & WNOHANG && !p->terminated)
    return 0;
  pid = p->pid;
  r = cpm_program_wait(pid, status);
  if (r) {
    errno = r == CPM_AGAIN ? EAGAIN : ECHILD;
    return -1;
  }
  return pid;
}
