#define _POSIX_C_SOURCE 200809L
#include "wifi_plan.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIFI_PLAN_TEXT_SIZE 512U

void rb_wifi_secure_zero(void *buffer, size_t size)
{
    volatile unsigned char *bytes = (volatile unsigned char *)buffer;
    while (size-- > 0U) *bytes++ = 0U;
}

bool rb_wifi_request_valid(const rb_wifi_request_t *request)
{
    return (request != NULL) && (rb_wifi_target_find(request->target) != NULL) &&
           (request->set_ssid || request->set_password) &&
           (!request->set_ssid || rb_wifi_ssid_ok(request->ssid)) &&
           (!request->set_password || rb_wifi_password_ok(request->password));
}

static int copy_field(char *out, size_t size, const char *value)
{
    size_t length = strlen(value);
    if (length >= size) return -1;
    (void)memcpy(out, value, length + 1U);
    return 0;
}

static int parse_plan(char *text, rb_wifi_plan_t *plan)
{
    char *line = text;
    unsigned int seen = 0U;
    (void)memset(plan, 0, sizeof(*plan));
    while ((line != NULL) && (*line != '\0')) {
        char *next = strchr(line, '\n');
        char *value = strchr(line, '=');
        int bad = 0;
        if (next != NULL) *next++ = '\0';
        if (value == NULL) return -1;
        *value++ = '\0';
        if (strcmp(line, "kind") == 0) { bad = strcmp(value, "wifi"); seen |= 1U; }
        else if (strcmp(line, "target") == 0) { bad = copy_field(plan->request.target, sizeof(plan->request.target), value); seen |= 2U; }
        else if (strcmp(line, "ssid") == 0) { bad = copy_field(plan->request.ssid, sizeof(plan->request.ssid), value); plan->request.set_ssid = true; }
        else if (strcmp(line, "password") == 0) { bad = copy_field(plan->request.password, sizeof(plan->request.password), value); plan->request.set_password = true; }
        else if (strcmp(line, "baseline_ssid") == 0) { bad = copy_field(plan->baseline_ssid, sizeof(plan->baseline_ssid), value); seen |= 4U; }
        else if (strcmp(line, "health_token") == 0) { bad = copy_field(plan->health_token, sizeof(plan->health_token), value); seen |= 8U; }
        else if (strcmp(line, "expires") == 0) { char *end; plan->expires = (int64_t)strtoll(value, &end, 10); bad = (*end != '\0'); seen |= 16U; }
        else bad = 1;
        if (bad != 0) return -1;
        line = next;
    }
    return ((seen == 31U) && rb_wifi_request_valid(&plan->request) &&
            rb_network_plan_token_valid(plan->health_token)) ? 0 : -1;
}

int rb_wifi_plan_create(rb_context_t *context, const rb_wifi_request_t *request,
                        const char *baseline_ssid, int64_t now, rb_wifi_plan_t *plan)
{
    char text[WIFI_PLAN_TEXT_SIZE];
    int written;
    int result;
    if ((plan == NULL) || !rb_wifi_request_valid(request) || (baseline_ssid == NULL) ||
        (strchr(baseline_ssid, '\n') != NULL)) {
        errno = EINVAL;
        return -1;
    }
    (void)memset(plan, 0, sizeof(*plan));
    if (copy_field(plan->baseline_ssid, sizeof(plan->baseline_ssid), baseline_ssid) != 0) {
        errno = EINVAL;
        return -1;
    }
    if ((rb_plan_new_token(plan->token, sizeof(plan->token)) != 0) ||
        (rb_plan_new_token(plan->health_token, sizeof(plan->health_token)) != 0)) return -1;
    plan->request = *request;
    plan->expires = now + RB_WIFI_PLAN_TTL_SECONDS;
    written = snprintf(text, sizeof(text),
                       "kind=wifi\ntarget=%s\n%s%s%s%s%s%sbaseline_ssid=%s\nhealth_token=%s\nexpires=%" PRId64 "\n",
                       request->target,
                       request->set_ssid ? "ssid=" : "", request->set_ssid ? request->ssid : "",
                       request->set_ssid ? "\n" : "",
                       request->set_password ? "password=" : "",
                       request->set_password ? request->password : "",
                       request->set_password ? "\n" : "",
                       plan->baseline_ssid, plan->health_token, plan->expires);
    result = ((written < 0) || ((size_t)written >= sizeof(text))) ? -1
           : rb_plan_write(context, plan->token, text, (size_t)written);
    rb_wifi_secure_zero(text, sizeof(text));
    return result;
}

int rb_wifi_plan_take(rb_context_t *context, const char *token, int64_t now, rb_wifi_plan_t *plan)
{
    char text[WIFI_PLAN_TEXT_SIZE];
    int result = -1;
    if (plan == NULL) { errno = EINVAL; return -1; }
    if (rb_plan_read(context, token, text, sizeof(text)) != 0) return -1;
    if (parse_plan(text, plan) != 0) {
        errno = EINVAL;
    } else if (rb_plan_remove(context, token) != 0) {
        /* Never use a plan that might be used again. */
    } else if (now >= plan->expires) {
        errno = ETIMEDOUT;
    } else {
        (void)snprintf(plan->token, sizeof(plan->token), "%s", token);
        result = 0;
    }
    rb_wifi_secure_zero(text, sizeof(text));
    if (result != 0) {
        int saved = errno;
        rb_wifi_secure_zero(plan, sizeof(*plan));
        errno = saved;
    }
    return result;
}

