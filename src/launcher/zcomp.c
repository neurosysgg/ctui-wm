/* ptys, fork() and kill() are POSIX/XSI, not C11 */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE

#include "launcher/zcomp.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* The rc. compadd's own option parsing, cut down to what the rows need:
 * clustered flags (-Qf, -ld <arr>), an option's argument attached or
 * next, and -O/-A/-D (a completion function collecting matches for
 * itself) passed straight through; -o's order words may come as the next
 * argument. At most 5000 rows per query (`man ` has 60000). The wrapper returns
 * 0 for "added" so callers don't go on to their fallbacks. */
static const char RC[] =
    "# written by ctui-wm (src/launcher/zcomp.c): the launcher's completion shell\n"
    "PS1= PS2= RPS1= PROMPT_EOL_MARK=\n"
    "unsetopt zle_bracketed_paste beep\n"
    "zle_highlight=()\n"
    "() {\n"
    "  local d=${XDG_CACHE_HOME:-$HOME/.cache}/ctui-wm\n"
    "  [[ -d $d ]] || mkdir -p $d\n"
    "  autoload -Uz compinit\n"
    "  compinit -i -d $d/zcompdump\n"
    "}\n"
    "zstyle ':completion:*' matcher-list "
    "'m:{[:lower:][:upper:]}={[:upper:][:lower:]}'\n"
    "zstyle ':completion:*' completer _complete _ignored\n"
    "bindkey -e\n"
    "__ctui_wm_complete() {\n"
    "  __ctui_wm_rows=0\n"
    "  print -rn -- $'\\x02'\"$BUFFER\"$'\\x1f'\n"
    "  zle complete-word\n"
    "  print -rn -- $'\\x03'\n"
    "}\n"
    "zle -N __ctui_wm_complete\n"
    "bindkey '^I' __ctui_wm_complete\n"
    "compadd() {\n"
    "  setopt localoptions extendedglob norcexpandparam\n"
    "  local a c v i=1 k group=-default- sorted=1 dvar apre hpre hsuf asuf\n"
    "  local hasS=0 Q=0 F=0\n"
    "  while (( i <= $# )); do\n"
    "    a=${@[i]}\n"
    "    [[ $a == (-|--) || $a != -?* ]] && break\n"
    "    for (( k = 2; k <= $#a; k++ )); do\n"
    "      c=$a[k]\n"
    "      if [[ $c == o ]]; then\n"
    "        v=$a[k+1,-1]\n"
    "        if [[ -z $v && ${@[i+1]} == (match|nosort|numeric|reverse)(,*|) ]]; then\n"
    "          (( i++ )); v=${@[i]}\n"
    "        fi\n"
    "        [[ $v == *nosort* ]] && sorted=0\n"
    "        break\n"
    "      fi\n"
    "      if [[ $c == [PSpsiIWdJVXxrRMFOADE] ]]; then\n"
    "        if (( k < $#a )); then v=$a[k+1,-1]; else (( i++ )); v=${@[i]}; fi\n"
    "        case $c in\n"
    "          ([OAD]) builtin compadd \"$@\"; return ;;\n"
    "          (d) dvar=$v ;;\n"
    "          (J) group=$v sorted=1 ;;\n"
    "          (V) group=$v sorted=0 ;;\n"
    "          (P) apre=$v ;;\n"
    "          (p) hpre=$v ;;\n"
    "          (s) hsuf=$v ;;\n"
    "          (S) asuf=$v hasS=1 ;;\n"
    "        esac\n"
    "        break\n"
    "      fi\n"
    "      [[ $c == Q ]] && Q=1\n"
    "      [[ $c == f ]] && F=1\n"
    "    done\n"
    "    (( i++ ))\n"
    "  done\n"
    "  local -a __hits __dscr\n"
    "  if [[ -n $dvar ]]; then\n"
    /* a literal "(a b,c)" list, split as the builtin does (blanks and
     * commas, a backslash escapes, the first ")" ends it): never eval'd,
     * since a completer may pass text it didn't write */
    "    if [[ $dvar == \\(* ]]; then\n"
    "      local w= ch j\n"
    "      for (( j = 2; j <= $#dvar; j++ )); do\n"
    "        ch=$dvar[j]\n"
    "        if [[ $ch == \\\\ && j -lt $#dvar ]]; then w+=$dvar[++j]\n"
    "        elif [[ $ch == [,[:blank:]\\)] ]]; then\n"
    "          [[ -n $w ]] && __dscr+=( \"${w#$'\\n'}\" ); w=\n"
    "          [[ $ch == \\) ]] && break\n"
    "        else w+=$ch; fi\n"
    "      done\n"
    "    else __dscr=( \"${(@P)dvar}\" ); fi\n"
    "  fi\n"
    "  builtin compadd -A __hits -D __dscr \"$@\"\n"
    "  (( $#__hits )) || return 1\n"
    "  local h f flags d\n"
    "  for (( i = 1; i <= $#__hits; i++ )); do\n"
    "    (( __ctui_wm_rows++ < 5000 )) || break\n"
    "    h=$__hits[i]\n"
    "    [[ $h == *[$'\\t\\n']* ]] && continue\n"
    "    flags=\n"
    "    (( Q )) && flags+=Q\n"
    "    if (( F )); then\n"
    "      f=$apre$hpre$h\n"
    "      (( Q )) && f=${(Q)f}\n"
    "      f=${(Q)IPREFIX}$f\n"
    "      [[ $f == \\~(/*|) ]] && f=$HOME${f#\\~}\n"
    "      if [[ -d $f ]]; then flags+=d\n"
    "      elif [[ -x $f ]]; then flags+=x\n"
    "      else flags+=f; fi\n"
    "    fi\n"
    "    (( hasS )) && flags+=\"S=$asuf\"\n"
    "    d=\n"
    "    if (( $#__dscr >= i )); then\n"
    "      d=${__dscr[i]#$h}\n"
    "      d=${${d##[[:space:]]#}#-- }\n"
    "      [[ $d == $h ]] && d=\n"
    "      d=${d//[$'\\t\\n']/ }\n"
    "    fi\n"
    "    print -rn -- \"$group\"$'\\t'$sorted$'\\t'\"$IPREFIX\"$'\\t'"
    "\"$apre$hpre\"$'\\t'\"$h\"$'\\t'\"$hsuf\"$'\\t'\"$flags\"$'\\t'\"$d\"$'\\n'\n"
    "  done\n"
    "  return 0\n"
    "}\n"
    "print -rn -- $'\\x01'\n";

static int write_rc(const char *dir) {
  char path[4096];
  char tmp[4200];

  mkdir(dir, 0700);
  snprintf(path, sizeof path, "%s/.zshrc", dir);
  snprintf(tmp, sizeof tmp, "%s.%d", path, (int)getpid());
  FILE *file = fopen(tmp, "w");

  if (!file) {
    return -1;
  }

  int ok = fputs(RC, file) >= 0;
  ok &= fclose(file) == 0;

  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_zcomp_start(CTUI_WM_ZCOMP *z, const char *dir, const char *cwd) {
  *z = (CTUI_WM_ZCOMP){.fd = -1, .pid = -1};
  if (write_rc(dir) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:ZCOMP] - can't write the rc into %s\n", dir);
    return -1;
  }

  int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0) {
    if (master >= 0) {
      close(master);
    }

    return -1;
  }

  const char *pts = ptsname(master);
  char slave_name[256];

  if (!pts || snprintf(slave_name, sizeof slave_name, "%s", pts) >=
                  (int)sizeof slave_name) {
    close(master);
    return -1;
  }

  /* wide, so zle never wraps the line */
  struct winsize size = {.ws_row = 24, .ws_col = 1000};
  ioctl(master, TIOCSWINSZ, &size);

  pid_t pid = fork();
  if (pid < 0) {
    close(master);
    return -1;
  }

  if (pid == 0) {
    setsid();
    int slave = open(slave_name, O_RDWR);

    if (slave < 0) {
      _exit(127);
    }

    ioctl(slave, TIOCSCTTY, 0);
    struct termios term_attrs;

    if (tcgetattr(slave, &term_attrs) == 0) {
      term_attrs.c_oflag &= ~(tcflag_t)OPOST; /* rows end in \n, not \r\n */
      tcsetattr(slave, TCSANOW, &term_attrs);
    }

    dup2(slave, 0);
    dup2(slave, 1);
    dup2(slave, 2);

    if (slave > 2) {
      close(slave);
    }

    if (cwd && chdir(cwd) != 0) {
      _exit(127);
    }

    setenv("ZDOTDIR", dir, 1);
    if (!getenv("TERM")) {
      setenv("TERM", "xterm", 1);
    }

    execlp("zsh", "zsh", "-d", "-i", (char *)NULL);
    _exit(127);
  }

  fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
  z->fd = master;
  z->pid = pid;
  z->busy = 1; /* until the rc has run */
  ctui_logf(E_INF, "[CTUI_WM:ZCOMP] - zsh %d started @ tick %d\n", (int)pid,
            ctui_tick_advance());

  return 0;
}

int ctui_wm_zcomp_ask(CTUI_WM_ZCOMP *z, const char *line) {
  if (z->fd < 0 || !z->ready) {
    return -1;
  }

  /* the line goes to zsh's line editor as keystrokes: a control byte in
   * it would be one of ours (\r runs what's there) */
  for (const char *cur = line; *cur; cur++) {
    if ((unsigned char)*cur < 0x20 || *cur == 0x7f) {
      return -1;
    }
  }

  /* ctrl+c aborts a query still running (zsh keeps what's typed after
   * it), ctrl+u (kill-whole-line) drops the last query's line */
  char buf[sizeof z->line + 3];
  int written =
      snprintf(buf, sizeof buf, "%s\x15%s\t", z->busy ? "\x03" : "", line);

  if (written < 0 || (size_t)written >= sizeof buf) {
    return -1;
  }

  for (int off = 0; off < written;) {
    ssize_t w = write(z->fd, buf + off, (size_t)(written - off));
    if (w < 0 && errno != EINTR && errno != EAGAIN) {
      return -1;
    }

    off += w > 0 ? (int)w : 0;
  }

  snprintf(z->line, sizeof z->line, "%s", line);
  z->busy = 1;
  z->answered = 0;

  return 0;
}

/* drops the first `count` bytes of the input */
static void consume(CTUI_WM_ZCOMP *z, size_t count) {
  memmove(z->in, z->in + count, z->len - count);
  z->len -= count;
}

/* takes the rc's \x01, then answers off the input: \x02 <the line> \x1f
 * <rows> \x03. An aborted query leaves a \x02 without its \x03, and
 * answers to earlier lines may still come in: only the last \x02 before a
 * \x03 counts, and only if its line is z->line. 1 if that came. */
static int take_answer(CTUI_WM_ZCOMP *z) {
  if (!z->ready) {
    char *one = memchr(z->in, '\x01', z->len);
    if (!one) {
      return 0;
    }

    consume(z, (size_t)(one - z->in) + 1);
    z->ready = 1;
    z->busy = 0;

    return 1;
  }

  int answered = 0;
  char *end;

  while ((end = memchr(z->in, '\x03', z->len))) {
    char *start = NULL;
    for (char *cur = z->in; cur < end; cur++) {
      start = *cur == '\x02' ? cur : start;
    }

    char *sep = start ? memchr(start, '\x1f', (size_t)(end - start)) : NULL;
    size_t line_len = sep ? (size_t)(sep - start - 1) : 0;

    if (sep && z->busy && line_len == strlen(z->line) &&
        memcmp(start + 1, z->line, line_len) == 0) {
      free(z->rows);
      size_t size = (size_t)(end - sep - 1);
      z->rows = malloc(size + 1);
      size_t slot = 0;

      for (size_t i = 0; i < size; i++) {
        if (sep[1 + i] != '\r') {
          z->rows[slot++] = sep[1 + i];
        }
      }

      z->rows[slot] = '\0';
      z->busy = 0;
      z->answered = answered = 1;
    }

    consume(z, (size_t)(end - z->in) + 1);
  }

  return answered;
}

int ctui_wm_zcomp_read(CTUI_WM_ZCOMP *z) {
  if (z->fd < 0) {
    return -1;
  }

  int answered = 0;
  for (;;) {
    char buf[65536];
    ssize_t got = read(z->fd, buf, sizeof buf);

    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got < 0 && errno == EAGAIN) {
      break;
    }

    if (got <= 0) {
      /* EIO: zsh exited */
      ctui_logf(E_WRN, "[CTUI_WM:ZCOMP] - zsh %d is gone @ tick %d\n",
                (int)z->pid, ctui_tick_advance());
      ctui_wm_zcomp_stop(z);
      return -1;
    }

    if (z->len + (size_t)got + 1 > z->cap) {
      z->cap = (z->len + (size_t)got + 1) * 2;
      z->in = realloc(z->in, z->cap);
    }

    memcpy(z->in + z->len, buf, (size_t)got);
    z->len += (size_t)got;
    answered |= take_answer(z);
  }

  return answered;
}

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

int ctui_wm_zcomp_wait(CTUI_WM_ZCOMP *z, int timeout_ms) {
  long end = now_ms() + timeout_ms;
  for (;;) {
    int rc = ctui_wm_zcomp_read(z);
    if (rc != 0) {
      return rc;
    }

    long left = end - now_ms();
    if (left <= 0) {
      return 0;
    }

    struct pollfd poll_fd = {.fd = z->fd, .events = POLLIN};
    poll(&poll_fd, 1, (int)left);
  }
}

void ctui_wm_zcomp_stop(CTUI_WM_ZCOMP *z) {
  if (z->fd >= 0) {
    close(z->fd);
    z->fd = -1;
  }

  if (z->pid > 0) {
    kill(z->pid, SIGKILL);
    waitpid(z->pid, NULL, 0);
    z->pid = -1;
  }

  free(z->in);
  free(z->rows);
  z->in = z->rows = NULL;
  z->len = z->cap = 0;
  z->ready = z->busy = z->answered = 0;
}
