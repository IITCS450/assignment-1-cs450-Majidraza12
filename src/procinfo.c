#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>

static void usage(const char *a){
  fprintf(stderr,"Usage: %s <pid>\n",a);
  exit(1);
}

static int isnum(const char *s){
  if (!s || !*s) return 0;
  for (; *s; s++) {
    if (!isdigit((unsigned char)*s)) return 0;
  }
  return 1;
}

static int read_file(const char *path, char **out, size_t *outlen) {
  *out = NULL;
  *outlen = 0;

  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;

  size_t cap = 1024;
  char *buf = (char *)malloc(cap);
  if (!buf) { close(fd); errno = ENOMEM; return -1; }

  size_t n = 0;
  for (;;) {
    if (n == cap) {
      cap *= 2;
      char *nb = (char *)realloc(buf, cap);
      if (!nb) { free(buf); close(fd); errno = ENOMEM; return -1; }
      buf = nb;
    }

    ssize_t r = read(fd, buf + n, cap - n);
    if (r < 0) { free(buf); close(fd); return -1; }
    if (r == 0) break;
    n += (size_t)r;
  }

  close(fd);


  char *nb = (char *)realloc(buf, n + 1);
  if (!nb) { free(buf); errno = ENOMEM; return -1; }
  buf = nb;
  buf[n] = '\0';

  *out = buf;
  *outlen = n;
  return 0;
}

static int parse_stat(const char *statbuf,
                      char *state, int *ppid,
                      unsigned long long *utime,
                      unsigned long long *stime) {
  const char *l = strchr(statbuf, '(');
  const char *r = strrchr(statbuf, ')');
  if (!l || !r || r < l) return -1;

  const char *p = r + 2;
  if (!p || !*p) return -1;

  char *tmp = strdup(p);
  if (!tmp) return -1;

  char *save = NULL;
  char *tok = strtok_r(tmp, " ", &save);
  if (!tok) { free(tmp); return -1; }
  *state = tok[0];

  tok = strtok_r(NULL, " ", &save);
  if (!tok) { free(tmp); return -1; }
  *ppid = atoi(tok);

  for (int field = 5; field <= 13; field++) {
    tok = strtok_r(NULL, " ", &save);
    if (!tok) { free(tmp); return -1; }
  }

  tok = strtok_r(NULL, " ", &save);
  if (!tok) { free(tmp); return -1; }
  *utime = strtoull(tok, NULL, 10);

  tok = strtok_r(NULL, " ", &save);
  if (!tok) { free(tmp); return -1; }
  *stime = strtoull(tok, NULL, 10);

  free(tmp);
  return 0;
}

static long parse_vmrss_kb(const char *statusbuf) {
  const char *p = statusbuf;
  while (p && *p) {
    const char *end = strchr(p, '\n');
    size_t len = end ? (size_t)(end - p) : strlen(p);

    if (len >= 6 && strncmp(p, "VmRSS:", 6) == 0) {
      const char *q = p + 6;
      while (*q && isspace((unsigned char)*q)) q++;
      char *stop = NULL;
      long kb = strtol(q, &stop, 10);
      if (stop == q) return -1;
      return kb;
    }
    p = end ? end + 1 : NULL;
  }
  return -1;
}

static void print_cmdline(const char *cmdbuf, size_t cmdlen) {
  if (cmdlen == 0 || cmdbuf[0] == '\0') {
    printf("cmdline=[empty]\n");
    return;
  }
  printf("cmdline=");
  for (size_t i = 0; i < cmdlen; i++) {
    char c = cmdbuf[i];
    if (c == '\0') c = ' ';
    putchar(c);
  }
  putchar('\n');
}

int main(int c,char**v){
  if(c!=2 || !isnum(v[1])) usage(v[0]);

  char stat_path[256], status_path[256], cmd_path[256];
  snprintf(stat_path, sizeof(stat_path), "/proc/%s/stat", v[1]);
  snprintf(status_path, sizeof(status_path), "/proc/%s/status", v[1]);
  snprintf(cmd_path, sizeof(cmd_path), "/proc/%s/cmdline", v[1]);

  char *statbuf = NULL, *statusbuf = NULL, *cmdbuf = NULL;
  size_t statlen = 0, statuslen = 0, cmdlen = 0;

  if (read_file(stat_path, &statbuf, &statlen) != 0) {
    fprintf(stderr, "error: cannot read %s: %s\n", stat_path, strerror(errno));
    return 1;
  }
  if (read_file(status_path, &statusbuf, &statuslen) != 0) {
    fprintf(stderr, "error: cannot read %s: %s\n", status_path, strerror(errno));
    free(statbuf);
    return 1;
  }
  if (read_file(cmd_path, &cmdbuf, &cmdlen) != 0) {
    fprintf(stderr, "error: cannot read %s: %s\n", cmd_path, strerror(errno));
    free(statbuf);
    free(statusbuf);
    return 1;
  }

  char state = '?';
  int ppid = -1;
  unsigned long long utime = 0, stime = 0;
  if (parse_stat(statbuf, &state, &ppid, &utime, &stime) != 0) {
    fprintf(stderr, "error: failed to parse %s\n", stat_path);
    free(statbuf); free(statusbuf); free(cmdbuf);
    return 1;
  }

  long vmrss_kb = parse_vmrss_kb(statusbuf);

  long ticks = sysconf(_SC_CLK_TCK);
  double cpu_seconds = (ticks > 0) ? (double)(utime + stime) / (double)ticks : -1.0;

  // Required outputs
  printf("state=%c\n", state);
  printf("ppid=%d\n", ppid);
  print_cmdline(cmdbuf, cmdlen);
  if (cpu_seconds >= 0.0) printf("cpu_seconds=%.3f\n", cpu_seconds);
  else printf("cpu_seconds=?\n");
  if (vmrss_kb >= 0) printf("vmrss_kb=%ld\n", vmrss_kb);
  else printf("vmrss_kb=?\n");

  free(statbuf);
  free(statusbuf);
  free(cmdbuf);
  return 0;
}
