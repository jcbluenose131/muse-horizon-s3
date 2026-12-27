#include "bridge_allowlist.h"
#include <stdio.h>
#include <string.h>

void bridge_store_init(bridge_store_t *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->magic = BRIDGE_STORE_MAGIC;
}

static bool parse_ipv4(const char *s, uint8_t out[4])
{
    if (!s || !*s) return false;
    unsigned a = 0, b = 0, c = 0, d = 0;
    char trailing = 0;
    if (sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &trailing) != 4) {
        return false;
    }
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    /* Reject leading zeros or weird whitespace by canonical roundtrip check */
    char canon[16];
    snprintf(canon, sizeof(canon), "%u.%u.%u.%u", a, b, c, d);
    if (strcmp(canon, s) != 0) return false;
    out[0] = (uint8_t)a; out[1] = (uint8_t)b; out[2] = (uint8_t)c; out[3] = (uint8_t)d;
    return true;
}

bool bridge_is_safe_lan_target(const char *ipv4, uint16_t port)
{
    if (port == 0) return false;
    uint8_t ip[4];
    if (!parse_ipv4(ipv4, ip)) return false;

    /* Must be private RFC1918 LAN IPv4 (rejects loopback 127.*, public internet, Tailscale 100.64.*, link-local) */
    bool is_rfc1918 =
        (ip[0] == 192 && ip[1] == 168) ||
        (ip[0] == 10) ||
        (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31);
    if (!is_rfc1918) return false;

    /* Hard-block network/broadcast (.0 / .255) and standard router gateways (.1) */
    if (ip[3] == 0 || ip[3] == 1 || ip[3] == 255) return false;

    /* Hard-block infrastructure / NAS / remote-admin / camera RTSP / Matrix local ports */
    static const uint16_t k_blocked_ports[] = {
        21, 22, 23, 25, 53, 111, 135, 139, 445,
        554,   /* RTSP security cameras */
        2049,  /* NFS */
        3306, 3389, /* MySQL / RDP */
        5000, 5001, /* Synology NAS DSM */
        5432, 5900, /* Postgres / VNC */
        6379, 8443, /* Redis / Tailscale Guard */
        18789, 18898, 18899, 18900, 18920 /* OpenClaw / Matrix internal services */
    };
    for (size_t i = 0; i < sizeof(k_blocked_ports) / sizeof(k_blocked_ports[0]); i++) {
        if (port == k_blocked_ports[i]) return false;
    }
    return true;
}

bool bridge_is_safe_http_path(const char *path)
{
    if (!path || path[0] != '/') return false;
    size_t n = strlen(path);
    if (n >= 96) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c <= 32 || c >= 127 || c == '@' || c == '\\') return false;
    }
    if (strstr(path, "..") != NULL) return false;
    return true;
}

static void copy_safe(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

bool bridge_propose_enroll(bridge_enroll_t *en, const char *req_id, const char *name,
                           const char *ipv4, uint16_t port, uint8_t proto,
                           const char *default_path, int64_t now_ms)
{
    if (!en || en->pending || !req_id || !*req_id || !name || !*name) return false;
    if (proto > 1) return false;
    if (!bridge_is_safe_lan_target(ipv4, port)) return false;
    if (default_path && *default_path && !bridge_is_safe_http_path(default_path)) return false;

    memset(en, 0, sizeof(*en));
    en->pending = true;
    en->expiry_ms = now_ms + 45000LL;
    copy_safe(en->req_id, sizeof(en->req_id), req_id);
    en->candidate.active = 1;
    en->candidate.proto = proto;
    en->candidate.port = port;
    copy_safe(en->candidate.name, sizeof(en->candidate.name), name);
    copy_safe(en->candidate.host, sizeof(en->candidate.host), ipv4);
    copy_safe(en->candidate.default_path, sizeof(en->candidate.default_path), default_path ? default_path : "/");
    return true;
}

int bridge_confirm_physical(bridge_store_t *s, bridge_enroll_t *en, bool approve, int64_t now_ms)
{
    if (!s || !en || !en->pending) return -1;
    if (now_ms >= en->expiry_ms) {
        en->pending = false;
        return -2; /* expired */
    }
    en->pending = false;
    if (!approve) return -3; /* user rejected */

    /* Update existing matching name or place in first free slot */
    int target = -1;
    for (int i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (s->dev[i].active && strcmp(s->dev[i].name, en->candidate.name) == 0) {
            target = i;
            break;
        }
        if (!s->dev[i].active && target < 0) target = i;
    }
    if (target < 0) return -4; /* full */

    s->dev[target] = en->candidate;
    uint8_t cnt = 0;
    for (int i = 0; i < BRIDGE_MAX_DEVICES; i++) if (s->dev[i].active) cnt++;
    s->count = cnt;
    return target;
}

bool bridge_remove_slot(bridge_store_t *s, int slot)
{
    if (!s || slot < 0 || slot >= BRIDGE_MAX_DEVICES || !s->dev[slot].active) return false;
    memset(&s->dev[slot], 0, sizeof(bridge_dev_t));
    uint8_t cnt = 0;
    for (int i = 0; i < BRIDGE_MAX_DEVICES; i++) if (s->dev[i].active) cnt++;
    s->count = cnt;
    return true;
}

const bridge_dev_t *bridge_authorize_call(const bridge_store_t *s, const char *name, const char *path)
{
    if (!s || s->magic != BRIDGE_STORE_MAGIC || !name || !*name) return NULL;
    if (!bridge_is_safe_http_path(path)) return NULL;
    for (int i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (s->dev[i].active && strcmp(s->dev[i].name, name) == 0) {
            if (!bridge_is_safe_lan_target(s->dev[i].host, s->dev[i].port)) return NULL;
            return &s->dev[i];
        }
    }
    return NULL;
}
