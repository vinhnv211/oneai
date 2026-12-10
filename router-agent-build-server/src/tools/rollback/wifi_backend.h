#ifndef ROUTER_AGENT_WIFI_BACKEND_H
#define ROUTER_AGENT_WIFI_BACKEND_H

#include <stdbool.h>
#include <stddef.h>

/* Wi-Fi targets this agent may change, and how the vendor firmware applies them. */
typedef struct {
    const char *section; /* UCI section in /etc/config/wireless (also the ifname) */
    const char *device;  /* UCI wifi-device the section must belong to */
    const char *radio;   /* vendor radio name for "/sbin/wifi reload <radio>" */
} rb_wifi_target_t;

#define RB_WIFI_RELOAD_TIMEOUT_SECONDS 60U

/* Returns the fixed table entry for a section name, or NULL if it is not supported. */
const rb_wifi_target_t *rb_wifi_target_find(const char *section);

/* Runs "/sbin/wifi reload [radio]" with fork+execve, fixed argv, minimal environment,
 * stdio on /dev/null and a timeout. radio must be NULL (all radios) or a radio from
 * the target table. Returns 0 only if the command exited with status 0; that alone
 * does not prove the new settings are live. */
int rb_wifi_reload(const char *radio, unsigned int timeout_seconds);

#define RB_WIFI_SSID_MAX 32U
#define RB_WIFI_PASSWORD_MIN 8U
#define RB_WIFI_PASSWORD_MAX 63U

/* The vendor quick-setting script puts these values inside double quotes in a
 * shell command, so only printable ASCII without " $ ` \ is accepted. */
bool rb_wifi_ssid_ok(const char *ssid);
bool rb_wifi_password_ok(const char *password);

/* Asks hostapd (control socket, STATUS) which SSID ifname is broadcasting now.
 * ifname must be a section from the target table. */
int rb_wifi_live_ssid(const char *ifname, char *out, size_t out_size);

#endif

