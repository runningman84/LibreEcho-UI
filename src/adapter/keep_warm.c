/* Periodic assistant reachability probe (#482). See keep_warm.h. */
#include "keep_warm.h"
#include "live_dns.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

void le_keep_warm_probe_init(struct le_keep_warm_probe *p)
{
    if (p) {
        p->fd = -1;
        p->deadline_ms = 0;
        memset(&p->target, 0, sizeof(p->target));
    }
}

int le_keep_warm_parse_url(const char *url, struct le_keep_warm_target *t)
{
    const char *rest, *colon;
    unsigned default_port;
    size_t host_length, i;

    if (!url || !t)
        return -1;
    if (!strncmp(url, "http://", 7)) {
        rest = url + 7;
        default_port = 80u;
    } else if (!strncmp(url, "https://", 8)) {
        rest = url + 8;
        default_port = 443u;
    } else {
        return -1;
    }
    colon = strchr(rest, ':');
    host_length = strcspn(rest, ":/");
    if (!host_length || host_length > LE_KEEP_WARM_HOST_MAX)
        return -1;
    for (i = 0; i < host_length; ++i) {
        unsigned char c = (unsigned char)rest[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-'))
            return -1;
    }
    memcpy(t->host, rest, host_length);
    t->host[host_length] = '\0';
    t->port = default_port;
    if (colon && colon == rest + host_length) {
        char *end = NULL;
        unsigned long value = strtoul(colon + 1, &end, 10);

        if (end == colon + 1 || value == 0UL || value > 65535UL)
            return -1;
        t->port = (unsigned)value;
        rest = end;
    } else {
        rest = rest + host_length;
    }
    if (*rest == '/')
        ++rest;
    return *rest == '\0' ? 0 : -1;
}

int le_keep_warm_start(struct le_keep_warm_probe *p,
                       const struct le_keep_warm_target *t,
                       int timeout_ms, unsigned long long now_ms)
{
    struct sockaddr_in endpoint;
    int fd;

    if (!p || !t || timeout_ms <= 0 || !t->host[0] || !t->port)
        return -1;
    if (p->fd >= 0)
        return 0;
    memset(&endpoint, 0, sizeof(endpoint));
    endpoint.sin_family = AF_INET;
    endpoint.sin_port = htons((uint16_t)t->port);
    if (inet_pton(AF_INET, t->host, &endpoint.sin_addr) != 1 &&
        le_live_dns_resolve_ipv4(t->host, NULL, &endpoint.sin_addr,
                                 timeout_ms) < 0)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (struct sockaddr *)&endpoint, sizeof(endpoint)) < 0 &&
        errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    p->fd = fd;
    p->deadline_ms = now_ms + (unsigned long long)timeout_ms;
    p->target = *t;
    return 1;
}

enum le_keep_warm_result le_keep_warm_poll(struct le_keep_warm_probe *p,
                                           unsigned long long now_ms)
{
    struct pollfd pfd;
    int error = 0;
    socklen_t error_length = sizeof(error);

    if (!p || p->fd < 0)
        return LE_KEEP_WARM_FAIL;
    pfd.fd = p->fd;
    pfd.events = POLLOUT;
    pfd.revents = 0;
    /* Zero timeout: the tick calls this once a second, so a probe never
       blocks the loop; the deadline does the waiting. */
    (void)poll(&pfd, 1, 0);
    if (getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &error, &error_length) < 0)
        error = errno;
    if (!error && (pfd.revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)))
        error = ECONNRESET;
    if (error || (pfd.revents & POLLERR)) {
        close(p->fd);
        p->fd = -1;
        return LE_KEEP_WARM_FAIL;
    }
    if (pfd.revents & POLLOUT) {
        close(p->fd);
        p->fd = -1;
        return LE_KEEP_WARM_OK;
    }
    if (now_ms >= p->deadline_ms) {
        close(p->fd);
        p->fd = -1;
        return LE_KEEP_WARM_FAIL;
    }
    return LE_KEEP_WARM_PENDING;
}
