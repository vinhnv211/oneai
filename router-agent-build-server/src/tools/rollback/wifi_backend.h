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

/* Returns the fixed table entry for a section name, or NULL if it is not supported.
 * "all" is not a section and is never found here. */
const rb_wifi_target_t *rb_wifi_target_find(const char *section);

/* Request target that means every entry of the table: the main AP of both bands
 * (rax0 and ra0) set to the same SSID/password in one guarded transaction. */
#define RB_WIFI_TARGET_ALL "all"
#define RB_WIFI_TARGETS_MAX 2U

/* Expands a request target ("all" or a section from the table) into table entries,
 * in table order. Returns the number written to out, or 0 if name is not supported
 * or out has room for fewer entries than name expands to. */
size_t rb_wifi_targets_expand(const char *name, const rb_wifi_target_t **out, size_t out_count);

/* Runs "/sbin/wifi reload [radio]" with fork+execve, fixed argv, minimal environment,
 * stdio on /dev/null and a timeout. radio must be NULL (all radios) or a radio from
 * the target table. Returns 0 only if the command exited with status 0; that alone
 * does not prove the new settings are live. */
int rb_wifi_reload(const char *radio, unsigned int timeout_seconds);
int rb_wifi_reload_checked(const char *radio, unsigned int timeout_seconds);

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

