/* Keep-warm probe unit tests (#482). See src/adapter/keep_warm.h. */
#include "keep_warm.h"

#include <assert.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int listener_fd = -1;

/* Bind an ephemeral loopback listener; returns its port, or -1. */
static int make_listener(unsigned *port)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(fd, 4) < 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) < 0) {
        close(fd);
        return -1;
    }
    *port = ntohs(addr.sin_port);
    return fd;
}

/* Poll until the probe settles or the attempt budget runs out. */
static enum le_keep_warm_result settle(struct le_keep_warm_probe *p,
                                       unsigned long long start_ms)
{
    int i;

    for (i = 0; i < 200; ++i) {
        enum le_keep_warm_result r = le_keep_warm_poll(p, start_ms + (unsigned)i * 50);

        if (r != LE_KEEP_WARM_PENDING)
            return r;
    }
    return LE_KEEP_WARM_PENDING;
}

static void test_parse_url(void)
{
    struct le_keep_warm_target t;

    assert(le_keep_warm_parse_url("http://homeassistant.local:8123", &t) == 0);
    assert(!strcmp(t.host, "homeassistant.local") && t.port == 8123);
    assert(le_keep_warm_parse_url("https://ma.example.org", &t) == 0);
    assert(!strcmp(t.host, "ma.example.org") && t.port == 443);
    assert(le_keep_warm_parse_url("http://10.0.50.9/", &t) == 0);
    assert(!strcmp(t.host, "10.0.50.9") && t.port == 80);
    assert(le_keep_warm_parse_url("http://x:81/path?y=1", &t) == -1);
    assert(le_keep_warm_parse_url("ftp://x", &t) == -1);
    assert(le_keep_warm_parse_url("http://", &t) == -1);
    assert(le_keep_warm_parse_url("http://x:0", &t) == -1);
    assert(le_keep_warm_parse_url("http://x:65536", &t) == -1);
    assert(le_keep_warm_parse_url(NULL, &t) == -1);
    assert(le_keep_warm_parse_url("http://x", NULL) == -1);
}

static void test_connect_ok(void)
{
    struct le_keep_warm_probe p;
    struct le_keep_warm_target t = { .host = "127.0.0.1", .port = 0 };
    unsigned port;
    int accepted = -1;

    listener_fd = make_listener(&port);
    assert(listener_fd >= 0);
    t.port = port;
    le_keep_warm_probe_init(&p);
    assert(p.fd == -1);
    assert(le_keep_warm_start(&p, &t, 2000, 1000) == 1);
    /* A second start while one is in flight is a no-op, not a new socket. */
    assert(le_keep_warm_start(&p, &t, 2000, 1000) == 0);
    assert(settle(&p, 1000) == LE_KEEP_WARM_OK);
    assert(p.fd == -1);
    accepted = accept(listener_fd, NULL, NULL);
    assert(accepted >= 0);
    close(accepted);
    close(listener_fd);
    listener_fd = -1;
}

static void test_connect_fail(void)
{
    struct le_keep_warm_probe p;
    /* TEST-NET-1: no route or no listener; either way the probe must fail
       within its deadline rather than hang or report OK. */
    struct le_keep_warm_target t = { .host = "192.0.2.1", .port = 9 };

    le_keep_warm_probe_init(&p);
    /* Either an immediate error (-1) or an in-flight connect (1); both are
       acceptable, a hang or a false OK is not. */
    assert(le_keep_warm_start(&p, &t, 300, 5000) != 0);
    if (p.fd >= 0)
        assert(settle(&p, 5000) == LE_KEEP_WARM_FAIL);
    assert(p.fd == -1);
}

static void test_bad_target(void)
{
    struct le_keep_warm_probe p;
    struct le_keep_warm_target t;

    le_keep_warm_probe_init(&p);
    memset(&t, 0, sizeof(t));
    assert(le_keep_warm_start(&p, &t, 100, 0) == -1);
    assert(le_keep_warm_start(&p, NULL, 100, 0) == -1);
    assert(le_keep_warm_start(&p, &t, 0, 0) == -1);
    /* Polling an idle probe is a failure, never a hang. */
    assert(le_keep_warm_poll(&p, 0) == LE_KEEP_WARM_FAIL);
}

int main(void)
{
    test_parse_url();
    test_connect_ok();
    test_connect_fail();
    test_bad_target();
    puts("test-keep-warm: ok");
    return 0;
}
