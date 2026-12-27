#ifndef LE_KEEP_WARM_H
#define LE_KEEP_WARM_H

/*
 * Periodic TCP reachability check that keeps the ARP/L2 path to the
 * assistant servers warm (#482).
 *
 * A wireless LibreEcho in Wi-Fi power save only answers ARP from peers it
 * has recently talked to, so an idle device is unreachable until it
 * initiates contact itself. The daemon drives this module from its one
 * per-second tick: every interval it opens one short-lived TCP connection
 * to each configured target (Home Assistant, Music Assistant). The
 * connection is never used for data; it exists so the ARP entry and the
 * power-save buffering state stay fresh in both directions.
 *
 * The probe is non-blocking: start() begins the connect, poll() finishes
 * it on a later tick. A target that does not answer within the timeout is
 * simply retried on the next interval.
 */

#include <stddef.h>

#define LE_KEEP_WARM_HOST_MAX 128
/* One attempt per minute by default; LIBREECHO_KEEPWARM_INTERVAL_MS
   overrides it for tests and constrained networks. */
#define LE_KEEP_WARM_DEFAULT_INTERVAL_MS 60000u
#define LE_KEEP_WARM_PROBE_TIMEOUT_MS 3000

enum le_keep_warm_result {
    LE_KEEP_WARM_PENDING = 0,
    LE_KEEP_WARM_OK = 1,
    LE_KEEP_WARM_FAIL = -1
};

struct le_keep_warm_target {
    char host[LE_KEEP_WARM_HOST_MAX + 1];
    unsigned port;
};

struct le_keep_warm_probe {
    int fd;                    /* -1 when no connect is in flight */
    unsigned long long deadline_ms;
    struct le_keep_warm_target target;
};

void le_keep_warm_probe_init(struct le_keep_warm_probe *p);

/*
 * Split "http://host[:port][/path]" or "https://host[:port][/path]" into a
 * target. The default port is 80 for http and 443 for https. Returns 0 on
 * success, -1 on anything else (including a host that is too long or an
 * out-of-range port).
 */
int le_keep_warm_parse_url(const char *url, struct le_keep_warm_target *t);

/*
 * Begin a non-blocking connect to target. Returns 1 when a connect was
 * started, 0 when one is already in flight, and -1 when the target is
 * unusable. now_ms is a monotonic millisecond clock; timeout_ms bounds the
 * whole attempt including DNS.
 */
int le_keep_warm_start(struct le_keep_warm_probe *p,
                       const struct le_keep_warm_target *t,
                       int timeout_ms, unsigned long long now_ms);

/*
 * Finish an in-flight probe. Returns LE_KEEP_WARM_PENDING while the connect
 * is still running, LE_KEEP_WARM_OK when it established, and
 * LE_KEEP_WARM_FAIL on error or deadline. The socket is always closed on
 * completion, so a completed probe is safe to start again.
 */
enum le_keep_warm_result le_keep_warm_poll(struct le_keep_warm_probe *p,
                                           unsigned long long now_ms);

#endif
