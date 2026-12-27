#include <assert.h>
#include <stdio.h>
#include "bridge_allowlist.c"

int main(void)
{
    assert(sizeof(bridge_store_t) < 1024);

    /* 1. Infrastructure Security Denylist red-team checks */
    assert(!bridge_is_safe_lan_target("192.168.1.1", 80));     /* router gateway */
    assert(!bridge_is_safe_lan_target("192.168.1.10", 5001));  /* Synology NAS */
    assert(!bridge_is_safe_lan_target("192.168.1.11", 22));    /* SSH */
    assert(!bridge_is_safe_lan_target("192.168.1.11", 445));   /* SMB */
    assert(!bridge_is_safe_lan_target("192.168.1.11", 3389));  /* RDP */
    assert(!bridge_is_safe_lan_target("192.168.1.241", 554));  /* RTSP camera */
    assert(!bridge_is_safe_lan_target("192.168.1.11", 18789)); /* OpenClaw */
    assert(!bridge_is_safe_lan_target("192.168.1.11", 18920)); /* Matrix Guard */
    assert(!bridge_is_safe_lan_target("127.0.0.1", 8080));     /* loopback */
    assert(!bridge_is_safe_lan_target("100.64.63.54", 8443));  /* Tailnet */
    assert(!bridge_is_safe_lan_target("8.8.8.8", 80));         /* public internet */
    assert(!bridge_is_safe_lan_target("192.168.1.255", 80));   /* broadcast */
    assert(bridge_is_safe_lan_target("192.168.1.50", 80));     /* legitimate LAN IoT plug/AC */

    /* 2. HTTP path injection checks */
    assert(!bridge_is_safe_http_path("http://evil.com/x"));
    assert(!bridge_is_safe_http_path("/api/../etc/passwd"));
    assert(!bridge_is_safe_http_path("/relay?on=1\r\nHost:evil"));
    assert(bridge_is_safe_http_path("/relay/0?turn=on"));

    /* 3. Physical Apple-Home-style enrollment workflow */
    bridge_store_t st;
    bridge_enroll_t en = {0};
    bridge_store_init(&st);

    /* Unapproved target is rejected */
    assert(bridge_authorize_call(&st, "客廳冷氣", "/power/on") == NULL);

    /* Malicious proposal rejected before even showing on screen */
    assert(!bridge_propose_enroll(&en, "r0", "NAS", "192.168.1.10", 5001, 0, "/", 1000));
    assert(!en.pending);

    /* Safe IoT proposal queued; user rejects first -> still unauthorized */
    assert(bridge_propose_enroll(&en, "r1", "客廳冷氣", "192.168.1.50", 80, 1, "/ac/toggle", 1000));
    assert(bridge_confirm_physical(&st, &en, false, 2000) == -3);
    assert(bridge_authorize_call(&st, "客廳冷氣", "/ac/toggle") == NULL);

    /* Safe IoT proposal approved via top-right orange button -> persisted & authorized */
    assert(bridge_propose_enroll(&en, "r2", "客廳冷氣", "192.168.1.50", 80, 1, "/ac/toggle", 3000));
    assert(bridge_confirm_physical(&st, &en, true, 5000) == 0);
    const bridge_dev_t *d = bridge_authorize_call(&st, "客廳冷氣", "/ac/toggle");
    assert(d != NULL && d->port == 80 && strcmp(d->host, "192.168.1.50") == 0);
    assert(bridge_authorize_call(&st, "客廳冷氣", "/../bad") == NULL);

    /* Removal revokes immediately */
    assert(bridge_remove_slot(&st, 0));
    assert(bridge_authorize_call(&st, "客廳冷氣", "/ac/toggle") == NULL);

    printf("PASS bridge_security: denylist / path-guard / physical-consent / allowlist (RAM=%zu B)\n",
           sizeof(bridge_store_t));
    return 0;
}
