// microhttpconnect.c
// Minimal HTTP CONNECT proxy with optional auth.
// Designed for MicroWARP: tiny footprint, simple, robust enough for daily use.
//
// Features:
// - Supports only: CONNECT host:port HTTP/1.1
// - Auth modes (env-driven via entrypoint wrapper):
//   * token:  Proxy-Authorization: MicroWARP <token>  OR  X-MicroWARP-Token: <token>
//   * basic:  Proxy-Authorization: Basic <base64(user:pass)>
//   * both:   accept either token or basic
// - Binds to given addr/port
//
// Build (Alpine):
//   gcc -Os -s -o microhttpconnect microhttpconnect.c

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef MAX_HDR
#define MAX_HDR 16384
#endif

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int sig) {
  (void)sig;
  g_stop = 1;
}

static int set_reuse(int fd) {
  int one = 1;
  return setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
}


static int b64_index(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// Minimal base64 decode (no whitespace). Returns bytes written or -1.
static int b64_decode(const char *in, unsigned char *out, int outlen) {
  int val = 0, valb = -8;
  int len = 0;
  for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
    if (*p == '=') break;
    int idx = b64_index((char)*p);
    if (idx < 0) return -1;
    val = (val << 6) + idx;
    valb += 6;
    if (valb >= 0) {
      if (len >= outlen) return -1;
      out[len++] = (unsigned char)((val >> valb) & 0xFF);
      valb -= 8;
    }
  }
  return len;
}

static int consttime_eq(const char *a, const char *b) {
  if (!a || !b) return 0;
  size_t la = strlen(a), lb = strlen(b);
  if (la != lb) return 0;
  unsigned char r = 0;
  for (size_t i = 0; i < la; i++) r |= (unsigned char)(a[i] ^ b[i]);
  return r == 0;
}

static char *trim(char *s) {
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
  char *e = s + strlen(s);
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
  *e = 0;
  return s;
}

static int parse_hostport(const char *s, char *host, size_t hostsz, char *port, size_t portsz) {
  // CONNECT authority-form: host:port
  const char *colon = strrchr(s, ':');
  if (!colon) return -1;
  size_t hlen = (size_t)(colon - s);
  size_t plen = strlen(colon + 1);
  if (hlen == 0 || plen == 0) return -1;
  if (hlen >= hostsz || plen >= portsz) return -1;

  // Strip optional [IPv6]
  if (s[0] == '[') {
    const char *rb = strchr(s, ']');
    if (!rb || rb > colon) return -1;
    hlen = (size_t)(rb - (s + 1));
    if (hlen >= hostsz) return -1;
    memcpy(host, s + 1, hlen);
    host[hlen] = 0;
  } else {
    memcpy(host, s, hlen);
    host[hlen] = 0;
  }

  memcpy(port, colon + 1, plen);
  port[plen] = 0;
  return 0;
}

static int dial_target(const char *host, const char *port) {
  struct addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_UNSPEC;

  struct addrinfo *res = NULL;
  int rc = getaddrinfo(host, port, &hints, &res);
  if (rc != 0) return -1;

  int fd = -1;
  for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) continue;
    if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  return fd;
}

static int send_all(int fd, const void *buf, size_t len) {
  const unsigned char *p = (const unsigned char *)buf;
  while (len) {
    ssize_t n = send(fd, p, len, 0);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    p += (size_t)n;
    len -= (size_t)n;
  }
  return 0;
}

static int respond(int cfd, int code, const char *msg) {
  // msg must include its own final CRLFCRLF if needed.
  char out[512];
  const char *reason = (code == 200) ? "Connection Established" : (code == 407) ? "Proxy Authentication Required" : "Bad Request";
  const char *tail = msg ? msg : "\r\n";
  int n = snprintf(out, sizeof(out), "HTTP/1.1 %d %s\r\n%s", code, reason, tail);
  if (n < 0) return -1;
  if ((size_t)n >= sizeof(out)) return -1;
  return send_all(cfd, out, (size_t)n);
}

static int auth_ok(const char *mode, const char *token, const char *basic_user, const char *basic_pass,
                   const char *hdr_proxy_auth, const char *hdr_token) {
  if (!mode || strcmp(mode, "none") == 0) return 1;

  int want_token = (strcmp(mode, "token") == 0 || strcmp(mode, "both") == 0);
  int want_basic = (strcmp(mode, "basic") == 0 || strcmp(mode, "both") == 0);

  if (want_token && token && *token) {
    // Accept token header OR Proxy-Authorization scheme
    if (hdr_token && consttime_eq(hdr_token, token)) return 1;
    if (hdr_proxy_auth) {
      const char *p = hdr_proxy_auth;
      while (*p == ' ' || *p == '\t') p++;
      const char *scheme = "MicroWARP";
      size_t sl = strlen(scheme);
      if (strncasecmp(p, scheme, sl) == 0) {
        p += sl;
        while (*p == ' ' || *p == '\t') p++;
        if (consttime_eq(p, token)) return 1;
      }
    }
  }

  if (want_basic && basic_user && basic_pass && *basic_user && *basic_pass) {
    if (!hdr_proxy_auth) return 0;
    const char *p = hdr_proxy_auth;
    while (*p == ' ' || *p == '\t') p++;
    const char *scheme = "Basic";
    size_t sl = strlen(scheme);
    if (strncasecmp(p, scheme, sl) != 0) return 0;
    p += sl;
    while (*p == ' ' || *p == '\t') p++;

    unsigned char dec[256];
    int dl = b64_decode(p, dec, (int)sizeof(dec) - 1);
    if (dl <= 0) return 0;
    dec[dl] = 0;

    char expect[256];
    snprintf(expect, sizeof(expect), "%s:%s", basic_user, basic_pass);
    return consttime_eq((const char *)dec, expect);
  }

  return 0;
}

static void relay(int a, int b) {
  unsigned char buf[8192];
  struct pollfd fds[2];
  fds[0].fd = a; fds[0].events = POLLIN;
  fds[1].fd = b; fds[1].events = POLLIN;

  while (!g_stop) {
    int rc = poll(fds, 2, 300000); // 5min idle timeout
    if (rc < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (rc == 0) break;

    for (int i = 0; i < 2; i++) {
      if (!(fds[i].revents & POLLIN)) continue;
      int src = fds[i].fd;
      int dst = (i == 0) ? b : a;
      ssize_t n = recv(src, buf, sizeof(buf), 0);
      if (n == 0) return;
      if (n < 0) {
        if (errno == EINTR) continue;
        return;
      }
      if (send_all(dst, buf, (size_t)n) < 0) return;
    }
  }
}

static void handle_client(int cfd, const char *mode, const char *token, const char *user, const char *pass) {
  char hdr[MAX_HDR + 1];
  unsigned char extra[MAX_HDR];
  int extra_len = 0;
  int got = 0;

  // Read until end of headers. Note: some clients may optimistically send
  // the first bytes of the tunneled stream (e.g., TLS ClientHello) in the
  // same TCP packet as the CONNECT headers. We must preserve those bytes.
  while (got < MAX_HDR && !g_stop) {
    ssize_t n = recv(cfd, hdr + got, (size_t)(MAX_HDR - got), 0);
    if (n == 0) return;
    if (n < 0) {
      if (errno == EINTR) continue;
      return;
    }
    got += (int)n;
    hdr[got] = 0;
    if (strstr(hdr, "\r\n\r\n")) break;
  }

  char *end = strstr(hdr, "\r\n\r\n");
  if (!end) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  int hdr_len = (int)((end - hdr) + 4);
  if (hdr_len < 4 || hdr_len > got) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  extra_len = got - hdr_len;
  if (extra_len > 0) {
    // Copy any post-header bytes for later forwarding to the target.
    if (extra_len > (int)sizeof(extra)) extra_len = (int)sizeof(extra);
    memcpy(extra, (unsigned char *)hdr + hdr_len, (size_t)extra_len);
  }

  // Terminate header string at the start of the CRLFCRLF.
  *end = 0;

  // Parse request line
  char *save = NULL;
  char *line = strtok_r(hdr, "\r\n", &save);
  if (!line) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  char method[16], target[512], ver[16];
  if (sscanf(line, "%15s %511s %15s", method, target, ver) != 3) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  if (strcasecmp(method, "CONNECT") != 0) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  // Parse relevant headers
  const char *h_proxy_auth = NULL;
  const char *h_token = NULL;

  for (char *h = strtok_r(NULL, "\r\n", &save); h; h = strtok_r(NULL, "\r\n", &save)) {
    if (*h == 0) break;
    char *colon = strchr(h, ':');
    if (!colon) continue;
    *colon = 0;
    char *k = trim(h);
    char *v = trim(colon + 1);

    if (strcasecmp(k, "Proxy-Authorization") == 0) {
      h_proxy_auth = v;
    } else if (strcasecmp(k, "X-MicroWARP-Token") == 0) {
      h_token = v;
    }
  }

  if (!auth_ok(mode, token, user, pass, h_proxy_auth, h_token)) {
    // 407
    // Advertise both; clients will pick basic if supported.
    respond(cfd, 407,
            "Proxy-Authenticate: Basic realm=\"MicroWARP\"\r\n"
            "Proxy-Authenticate: MicroWARP\r\n"
            "Connection: close\r\n\r\n");
    return;
  }

  char host[256], port[16];
  if (parse_hostport(target, host, sizeof(host), port, sizeof(port)) != 0) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  int tfd = dial_target(host, port);
  if (tfd < 0) {
    respond(cfd, 400, "Connection: close\r\n\r\n");
    return;
  }

  if (respond(cfd, 200, "Proxy-Agent: MicroWARP-HTTP\r\n\r\n") < 0) {
    close(tfd);
    return;
  }

  // Forward any buffered tunneled bytes (if client sent them early).
  if (extra_len > 0) {
    if (send_all(tfd, extra, (size_t)extra_len) < 0) {
      close(tfd);
      return;
    }
  }

  relay(cfd, tfd);
  close(tfd);
}

int main(int argc, char **argv) {
  const char *bind_addr = (argc > 1) ? argv[1] : "0.0.0.0";
  const char *bind_port = (argc > 2) ? argv[2] : "8080";

  const char *mode = getenv("HTTP_AUTH_MODE");
  if (!mode || !*mode) mode = "token";
  const char *token = getenv("HTTP_TOKEN");
  const char *user = getenv("HTTP_USER");
  const char *pass = getenv("HTTP_PASS");

  signal(SIGINT, on_sig);
  signal(SIGTERM, on_sig);
  signal(SIGPIPE, SIG_IGN);

  struct addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_UNSPEC;
  hints.ai_flags = AI_PASSIVE;

  struct addrinfo *res = NULL;
  int rc = getaddrinfo(bind_addr, bind_port, &hints, &res);
  if (rc != 0) {
    fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
    return 2;
  }

  int sfd = -1;
  for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
    sfd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (sfd < 0) continue;
    set_reuse(sfd);
    if (bind(sfd, ai->ai_addr, ai->ai_addrlen) != 0) {
      close(sfd);
      sfd = -1;
      continue;
    }
    if (listen(sfd, 128) != 0) {
      close(sfd);
      sfd = -1;
      continue;
    }
    break;
  }
  freeaddrinfo(res);

  if (sfd < 0) {
    fprintf(stderr, "Failed to bind %s:%s\n", bind_addr, bind_port);
    return 2;
  }

  fprintf(stderr, "[microhttpconnect] listening on %s:%s auth_mode=%s\n", bind_addr, bind_port, mode);

  while (!g_stop) {
    struct sockaddr_storage ss;
    socklen_t sl = sizeof(ss);
    int cfd = accept(sfd, (struct sockaddr *)&ss, &sl);
    if (cfd < 0) {
      if (errno == EINTR) continue;
      continue;
    }
    handle_client(cfd, mode, token, user, pass);
    close(cfd);
  }

  close(sfd);
  return 0;
}
