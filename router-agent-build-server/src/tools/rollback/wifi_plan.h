#ifndef ROUTER_AGENT_WIFI_PLAN_H
#define ROUTER_AGENT_WIFI_PLAN_H

#include "network_plan.h"
#include "wifi_backend.h"

#include <stdbool.h>
#include <stdint.h>

#define RB_WIFI_PLAN_TTL_SECONDS 300
#define RB_WIFI_HEALTH_WINDOW_SECONDS 180

typedef struct {
    char target[16];
    bool set_ssid;
    char ssid[RB_WIFI_SSID_MAX + 1U];
    bool set_password;
    char password[RB_WIFI_PASSWORD_MAX + 1U];
} rb_wifi_request_t;

typedef struct {
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char health_token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    rb_wifi_request_t request;
    char baseline_ssid[RB_WIFI_SSID_MAX + 1U];
    int64_t expires;
} rb_wifi_plan_t;

/* Target from the table, at least one change, and every changed value allowed. */
bool rb_wifi_request_valid(const rb_wifi_request_t *request);

/* Writes a new plan (0600 file, holds the password) valid for RB_WIFI_PLAN_TTL_SECONDS. */
int rb_wifi_plan_create(rb_context_t *context, const rb_wifi_request_t *request,
                        const char *baseline_ssid, int64_t now, rb_wifi_plan_t *plan);

/* Reads a Wi-Fi plan and deletes its file, so a token works once and the password
 * does not stay on flash. ENOENT: unknown token; EINVAL: not a Wi-Fi plan (left in
 * place); ETIMEDOUT: expired (deleted). */
int rb_wifi_plan_take(rb_context_t *context, const char *token, int64_t now, rb_wifi_plan_t *plan);

/* Overwrites secrets in memory so the password does not linger after use. */
void rb_wifi_secure_zero(void *buffer, size_t size);

#endif
