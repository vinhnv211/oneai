#ifndef ROUTER_AGENT_WIFI_UCI_H
#define ROUTER_AGENT_WIFI_UCI_H

#include "wifi_backend.h"
#include "rollback.h"

/* Options of one wifi-iface section that the Wi-Fi tools look at.
 * The password (key / sae_password) is never read back. */
typedef struct {
    char device[32];
    char mode[16];
    char disabled[8];
    char encryption[32];
    char sae[8];
    char ssid[RB_WIFI_SSID_MAX + 1U];
} rb_wifi_section_t;

/* 0 if the section read from UCI is the table's target: same device, AP mode,
 * enabled, and (when a password is to be set) encryption is not "none". */
int rb_wifi_section_check(const rb_wifi_target_t *target, const rb_wifi_section_t *section,
                          bool setting_password);

/* Vendor hostapd.lua uses sae_password instead of key when sae is "1". */
bool rb_wifi_uses_sae_password(const rb_wifi_section_t *section);

typedef struct {
    int (*read)(void *private_data, const rb_wifi_target_t *target, rb_wifi_section_t *out);
    /* ssid or password may be NULL to keep it; commits /etc/config/wireless. */
    int (*commit)(void *private_data, const rb_wifi_target_t *target, const char *ssid,
                  const char *password, bool set_sae_password);
} rb_wifi_uci_ops_t;

#ifndef ROUTER_AGENT_TEST_BACKEND
extern const rb_wifi_uci_ops_t rb_wifi_uci_native_ops;
#endif
/* Everything the Wi-Fi tools do to the system, so host tests can swap in fakes. */
typedef struct {
    const rb_wifi_uci_ops_t *uci;
    int (*reload)(const char *radio, unsigned int timeout_seconds);
    int (*live_ssid)(const char *ifname, char *out, size_t out_size);
    rb_apply_fn rollback_apply;   /* used by rollback after config.backup is restored */
    unsigned int verify_seconds;  /* how long to wait for hostapd to show the result */
} rb_wifi_system_t;
#endif
