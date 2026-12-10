#ifndef ROUTER_AGENT_WIFI_PLAN_H
#define ROUTER_AGENT_WIFI_PLAN_H

#include "network_plan.h"
#include "wifi_backend.h"

#include <stdbool.h>
#include <stdint.h>

#define RB_WIFI_PLAN_TTL_SECONDS 300
#define RB_WIFI_HEALTH_WINDOW_SECONDS 180

typedef struct {
    char target[16];   /* RB_WIFI_TARGET_ALL or a section from the target table */
    bool set_ssid;
    char ssid[RB_WIFI_SSID_MAX + 1U];
    bool set_password;
    char password[RB_WIFI_PASSWORD_MAX + 1U];
} rb_wifi_request_t;

typedef char rb_wifi_ssid_t[RB_WIFI_SSID_MAX + 1U];

typedef struct {
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char health_token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    rb_wifi_request_t request;
    /* SSID each target had at preview time, in rb_wifi_targets_expand() order. */
    size_t target_count;
    rb_wifi_ssid_t baseline_ssid[RB_WIFI_TARGETS_MAX];
    int64_t expires;
} rb_wifi_plan_t;

/* Target is "all" or from the table, at least one change, and every changed value allowed. */
bool rb_wifi_request_valid(const rb_wifi_request_t *request);

/* Writes a new plan (0600 file, holds the password) valid for RB_WIFI_PLAN_TTL_SECONDS.
 * baseline_ssid holds one SSID per target of the request, in rb_wifi_targets_expand()
 * order; baseline_count must equal that number of targets. */
int rb_wifi_plan_create(rb_context_t *context, const rb_wifi_request_t *request,
                        const rb_wifi_ssid_t *baseline_ssid, size_t baseline_count,
                        int64_t now, rb_wifi_plan_t *plan);

/* Reads a Wi-Fi plan and deletes its file, so a token works once and the password
 * does not stay on flash. ENOENT: unknown token; EINVAL: not a Wi-Fi plan (left in
 * place); ETIMEDOUT: expired (deleted). */
int rb_wifi_plan_take(rb_context_t *context, const char *token, int64_t now, rb_wifi_plan_t *plan);

/* Overwrites secrets in memory so the password does not linger after use. */
void rb_wifi_secure_zero(void *buffer, size_t size);

#endif
