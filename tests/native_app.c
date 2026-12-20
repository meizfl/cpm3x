/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
static volatile sig_atomic_t caught;
static void handler(int sig) {
  if (sig == SIGUSR1 || sig == SIGINT)
    ++caught;
}
#define REQUIRE(x)                                                             \
  do {                                                                         \
    if (!(x)) {                                                                \
      printf("Native ABI failure line %d errno %d\n", __LINE__, errno);        \
      return 77;                                                               \
    }                                                                          \
  } while (0)
int main(int argc, char **argv) {
  if (argc > 2 && !strcmp(argv[1], "mutate-argv")) {
    argv[0] = argv[2];
    argv[1] = NULL;
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "input")) {
    char input[64];
    struct sigaction a = {0};
    a.sa_handler = handler;
    REQUIRE(sigaction(SIGINT, &a, NULL) == 0);
    puts("CPM3X-TTY-INPUT-READY");
    fflush(stdout);
    ssize_t n = read(0, input, sizeof(input));
    REQUIRE(n == 3 && !memcmp(input, "ac\n", 3));
    puts("CPM3X-TTY-EOF-READY");
    fflush(stdout);
    REQUIRE(read(0, input, sizeof(input)) == 0);
    puts("CPM3X-TTY-INT-READY");
    fflush(stdout);
    errno = 0;
    REQUIRE(read(0, input, sizeof(input)) == -1 && errno == EINTR &&
            caught == 1);
    puts("CPM3X TTY INPUT PASS: canonical edit, EOF and Ctrl-C handler");
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "suspend")) {
    struct sigaction action = {0};
    sigset_t mask;
    action.sa_handler = handler;
    REQUIRE(sigaction(SIGUSR1, &action, NULL) == 0 && sigemptyset(&mask) == 0);
    errno = 0;
    REQUIRE(sigsuspend(&mask) == -1 && errno == EINTR && caught == 1);
    puts("CPM3X SIGSUSPEND PASS");
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "terminate")) {
    REQUIRE(kill(getpid(), SIGTERM) == 0);
    return 78;
  }
  if (argc > 1 && !strcmp(argv[1], "exec")) {
    struct sigaction action = {0};
    action.sa_handler = SIG_IGN;
    REQUIRE(sigaction(SIGUSR2, &action, NULL) == 0);
    int fd = open("/tmp/exec-close", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    REQUIRE(fd >= 0);
    char number[32], pid[32];
    snprintf(number, sizeof(number), "%d", fd);
    snprintf(pid, sizeof(pid), "%d", getpid());
    char *args[] = {"native-app", "after-exec", number, pid, NULL};
    char *env[] = {"CPM3X_EXEC=yes", NULL};
    REQUIRE(execve("/bin/native-app.COM", args, env) == 0);
    return 79;
  }
  if (argc > 1 && !strcmp(argv[1], "after-exec")) {
    REQUIRE(argc == 4 && getpid() == atoi(argv[3]));
    REQUIRE(getenv("CPM3X_EXEC") && !strcmp(getenv("CPM3X_EXEC"), "yes"));
    errno = 0;
    REQUIRE(fcntl(atoi(argv[2]), F_GETFD) == -1 && errno == EBADF);
    struct sigaction action;
    REQUIRE(sigaction(SIGUSR2, NULL, &action) == 0 &&
            action.sa_handler == SIG_IGN);
    puts("CPM3X EXECVE PASS: same PID, environment and close-on-exec");
    return 0;
  }
  struct sigaction action = {0}, old;
  sigset_t set, pending;
  action.sa_handler = handler;
  REQUIRE(sigemptyset(&action.sa_mask) == 0);
  REQUIRE(sigaction(SIGUSR1, &action, &old) == 0 && old.sa_handler == SIG_DFL);
  REQUIRE(sigemptyset(&set) == 0 && sigaddset(&set, SIGUSR1) == 0);
  REQUIRE(sigprocmask(SIG_BLOCK, &set, NULL) == 0 &&
          kill(getpid(), SIGUSR1) == 0 && caught == 0);
  REQUIRE(sigpending(&pending) == 0 && sigismember(&pending, SIGUSR1) == 1);
  REQUIRE(sigprocmask(SIG_UNBLOCK, &set, NULL) == 0 && caught == 1);
  REQUIRE(raise(SIGUSR1) == 0 && caught == 2);
  action.sa_handler = SIG_IGN;
  REQUIRE(sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0 &&
          caught == 2);
  errno = 0;
  REQUIRE(sigaction(SIGKILL, &action, NULL) == -1 && errno == EINVAL);
  struct termios term, changed;
  struct winsize window;
  REQUIRE(tcgetattr(0, &term) == 0 && (term.c_lflag & ICANON) &&
          ioctl(0, TIOCGWINSZ, &window) == 0 && window.ws_col);
  changed = term;
  changed.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
  changed.c_cc[VMIN] = 0;
  REQUIRE(tcsetattr(0, TCSANOW, &changed) == 0 && tcgetattr(0, &changed) == 0 &&
          !(changed.c_lflag & ICANON));
  REQUIRE(tcsetattr(0, TCSANOW, &term) == 0 && tcdrain(1) == 0);
  puts("CPM3X SIGNALS TTY PASS: blocked delivery, handlers and termios");
  return 0;
}
