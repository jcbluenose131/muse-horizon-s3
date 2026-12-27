/*
 * bridge_allowlist.h — Modern Hardware-Consent Smart Home Bridge (<3 KB RAM)
 *
 * Zero hardcoded IPs in C! Meta Muse's cloud brain identifies device protocols and
 * proposes an enrollment (horizon.bridge.enroll). The T-Display-S3 enforces:
 *   1. Hard-coded infrastructure denylist (blocks router .1, NAS :5001, SSH :22,
 *      SMB :445, RDP :3389, RTSP :554, OpenClaw/Matrix ports, and public IPs).
 *   2. Physical Apple-Home-style consent (top-right orange button required!).
 *   3. 6-slot NVS-persisted dynamic allowlist + strict HTTP path sanitization.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BRIDGE_MAX_DEVICES 6
#define BRIDGE_STORE_MAGIC 0x42524431u /* "BRD1" */

typedef struct {
    uint8_t active;
    uint8_t proto; /* 0 = HTTP GET, 1 = HTTP POST */
    uint16_t port;
    char name[25]; /* e.g. "客廳冷氣" */
    char host[16]; /* strict IPv4 literal "192.168.1.50" */
    char default_path[48]; /* optional quick-toggle path for S3 button UI */
} bridge_dev_t;

typedef struct {
    uint32_t magic;
    uint8_t count;
    uint8_t reserved[3];
    bridge_dev_t dev[BRIDGE_MAX_DEVICES];
} bridge_store_t; /* ~580 bytes! */

typedef struct {
    bool pending;
    bridge_dev_t candidate;
    char req_id[49];
    int64_t expiry_ms;
} bridge_enroll_t;

void bridge_store_init(bridge_store_t *s);

/* Hard infrastructure security filter: returns true ONLY for safe RFC1918 LAN IoT endpoints. */
bool bridge_is_safe_lan_target(const char *ipv4, uint16_t port);

/* Validate HTTP path (must start with '/', no CR/LF/whitespace/'..'). */
bool bridge_is_safe_http_path(const char *path);

/* Queue a Muse enrollment proposal for physical orange-button confirmation (45s TTL). */
bool bridge_propose_enroll(bridge_enroll_t *en, const char *req_id, const char *name,
                           const char *ipv4, uint16_t port, uint8_t proto,
                           const char *default_path, int64_t now_ms);

/* Commit (approve=true) or reject (approve=false) pending enrollment on physical button press. */
int bridge_confirm_physical(bridge_store_t *s, bridge_enroll_t *en, bool approve, int64_t now_ms);

/* Remove an enrolled device slot (0..5). */
bool bridge_remove_slot(bridge_store_t *s, int slot);

/* Authorize a horizon.bridge.call against NVS allowlist + path safety. Returns slot ptr or NULL. */
const bridge_dev_t *bridge_authorize_call(const bridge_store_t *s, const char *name, const char *path);

#ifdef __cplusplus
}
#endif
