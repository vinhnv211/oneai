#define _POSIX_C_SOURCE 200809L
#include "wifi_plan.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIFI_PLAN_TEXT_SIZE 768U
#define BASELINE_PREFIX "baseline_ssid."

void rb_wifi_secure_zero(void *buffer, size_t size)
{
    volatile unsigned char *bytes = (volatile unsigned char *)buffer;
    while (size-- > 0U) *bytes++ = 0U;
}

bool rb_wifi_request_valid(const rb_wifi_request_t *request)
{
    const rb_wifi_target_t *targets[RB_WIFI_TARGETS_MAX];
    return (request != NULL) &&
           (rb_wifi_targets_expand(request->target, targets, RB_WIFI_TARGETS_MAX) > 0U) &&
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

/* One "baseline_ssid.<section>=<ssid>" line: it must name the next target in order. */
static int parse_baseline(rb_wifi_plan_t *plan, const char *section, const char *value,
                          char (*sections)[16], size_t *count)
{
    if ((*count >= RB_WIFI_TARGETS_MAX) || (copy_field(sections[*count], sizeof(sections[0]), section) != 0)) return -1;
    if (copy_field(plan->baseline_ssid[*count], sizeof(plan->baseline_ssid[0]), value) != 0) return -1;
    (*count)++;
    return 0;
}

static int parse_plan(char *text, rb_wifi_plan_t *plan)
{
    char sections[RB_WIFI_TARGETS_MAX][16];
    const rb_wifi_target_t *targets[RB_WIFI_TARGETS_MAX];
    size_t baselines = 0U;
    size_t expected;
    size_t index;
    char *line = text;
    unsigned int seen = 0U;
    (void)memset(plan, 0, sizeof(*plan));
    (void)memset(sections, 0, sizeof(sections));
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
        else if (strncmp(line, BASELINE_PREFIX, strlen(BASELINE_PREFIX)) == 0) {
            bad = parse_baseline(plan, line + strlen(BASELINE_PREFIX), value, sections, &baselines);
            seen |= 4U;
        }
        else if (strcmp(line, "health_token") == 0) { bad = copy_field(plan->health_token, sizeof(plan->health_token), value); seen |= 8U; }
        else if (strcmp(line, "expires") == 0) { char *end; plan->expires = (int64_t)strtoll(value, &end, 10); bad = (*end != '\0'); seen |= 16U; }
        else bad = 1;
        if (bad != 0) return -1;
        line = next;
    }
    if ((seen != 31U) || !rb_wifi_request_valid(&plan->request) ||
        !rb_network_plan_token_valid(plan->health_token)) return -1;
    /* Exactly one baseline per target, in table order. */
    expected = rb_wifi_targets_expand(plan->request.target, targets, RB_WIFI_TARGETS_MAX);
    if (baselines != expected) return -1;
    for (index = 0U; index < expected; index++) {
        if (strcmp(sections[index], targets[index]->section) != 0) return -1;
    }
    plan->target_count = expected;
    return 0;
}

int rb_wifi_plan_create(rb_context_t *context, const rb_wifi_request_t *request,
                        const rb_wifi_ssid_t *baseline_ssid, size_t baseline_count,
                        int64_t now, rb_wifi_plan_t *plan)
{
    const rb_wifi_target_t *targets[RB_WIFI_TARGETS_MAX];
    char text[WIFI_PLAN_TEXT_SIZE];
    size_t count;
    size_t used;
    size_t index;
    int written;
    int result = -1;
    if ((plan == NULL) || !rb_wifi_request_valid(request) || (baseline_ssid == NULL)) {
        errno = EINVAL;
        return -1;
    }
    count = rb_wifi_targets_expand(request->target, targets, RB_WIFI_TARGETS_MAX);
    if (baseline_count != count) { errno = EINVAL; return -1; }
    (void)memset(plan, 0, sizeof(*plan));
    for (index = 0U; index < count; index++) {
        if ((strchr(baseline_ssid[index], '\n') != NULL) ||
            (copy_field(plan->baseline_ssid[index], sizeof(plan->baseline_ssid[0]), baseline_ssid[index]) != 0)) {
            errno = EINVAL;
            return -1;
        }
    }
    plan->target_count = count;
    if ((rb_plan_new_token(plan->token, sizeof(plan->token)) != 0) ||
        (rb_plan_new_token(plan->health_token, sizeof(plan->health_token)) != 0)) return -1;
    plan->request = *request;
    plan->expires = now + RB_WIFI_PLAN_TTL_SECONDS;

    written = snprintf(text, sizeof(text), "kind=wifi\ntarget=%s\n%s%s%s%s%s%s",
                       request->target,
                       request->set_ssid ? "ssid=" : "", request->set_ssid ? request->ssid : "",
                       request->set_ssid ? "\n" : "",
                       request->set_password ? "password=" : "",
                       request->set_password ? request->password : "",
                       request->set_password ? "\n" : "");
    if ((written < 0) || ((size_t)written >= sizeof(text))) goto done;
    used = (size_t)written;
    for (index = 0U; index < count; index++) {
        written = snprintf(text + used, sizeof(text) - used, BASELINE_PREFIX "%s=%s\n",
                           targets[index]->section, plan->baseline_ssid[index]);
        if ((written < 0) || ((size_t)written >= (sizeof(text) - used))) goto done;
        used += (size_t)written;
    }
    written = snprintf(text + used, sizeof(text) - used, "health_token=%s\nexpires=%" PRId64 "\n",
                       plan->health_token, plan->expires);
    if ((written < 0) || ((size_t)written >= (sizeof(text) - used))) goto done;
    used += (size_t)written;
    result = rb_plan_write(context, plan->token, text, used);
done:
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
