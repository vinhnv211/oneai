#define _POSIX_C_SOURCE 200809L
/* wifi_set_preview / wifi_set_apply / wifi_set_health_confirm for rax0, ra0, or
 * "all" (both, same SSID/password, one guarded transaction).
 * The password never appears in a response, an error or a log. */
#include "common/tool_common.h"
#include "router_tool_api.h"
#include "rollback/rollback.h"
#include "rollback/wifi_plan.h"
#include "rollback/wifi_uci.h"
#ifndef ROUTER_AGENT_TEST_BACKEND
#include "rollback/native_apply.h"
#endif

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef ROUTER_AGENT_TEST_BACKEND
extern const rb_wifi_system_t router_wifi_test_system;
static const rb_wifi_system_t *const wifi_system = &router_wifi_test_system;
#define WIFI_STATE_ROOT ROUTER_AGENT_TEST_STATE_ROOT
#define WIFI_CONFIG_ROOT ROUTER_AGENT_TEST_CONFIG_ROOT
#else
static const rb_wifi_system_t native_system = {
    &rb_wifi_uci_native_ops, rb_wifi_reload, rb_wifi_live_ssid, rb_native_apply, 30U
};
static const rb_wifi_system_t *const wifi_system = &native_system;
#define WIFI_STATE_ROOT "/etc/router-agent"
#define WIFI_CONFIG_ROOT "/etc/config"
#endif

#define FAIL(code, message) tool_print_error_to_buffer((code), (message), output, output_size)

/* ---- strict flat JSON object: string or boolean values, no escapes ---- */

typedef struct {
    const char *name;
    char *text;   /* string destination, or NULL for a boolean */
    size_t size;
    bool *flag;   /* boolean destination when text is NULL */
    bool seen;
} json_field_t;

enum { JSON_OK = 0, JSON_BAD = 1, JSON_UNKNOWN_FIELD = 2 };

static const char *skip_ws(const char *s)
{
    while ((*s == ' ') || (*s == '\t') || (*s == '\n') || (*s == '\r')) s++;
    return s;
}

static const char *read_string(const char *s, char *out, size_t size)
{
    size_t length = 0U;
    if (*s++ != '"') return NULL;
    while (*s != '"') {
        if ((*s == '\0') || (*s == '\\') || ((unsigned char)*s < 0x20U) || ((length + 1U) >= size)) return NULL;
        out[length++] = *s++;
    }
    out[length] = '\0';
    return s + 1;
}

static int parse_object(const char *json, json_field_t *fields, size_t count)
{
    const char *s = skip_ws(json);
    if (*s++ != '{') return JSON_BAD;
    s = skip_ws(s);
    if (*s == '}') return (*skip_ws(s + 1) == '\0') ? JSON_OK : JSON_BAD;
    for (;;) {
        char key[32];
        size_t index = 0U;
        s = read_string(s, key, sizeof(key));
        if (s == NULL) return JSON_BAD;
        s = skip_ws(s);
        if (*s++ != ':') return JSON_BAD;
        s = skip_ws(s);
        while ((index < count) && (strcmp(fields[index].name, key) != 0)) index++;
        if (index == count) return JSON_UNKNOWN_FIELD;
        if (fields[index].seen) return JSON_BAD;
        fields[index].seen = true;
        if (fields[index].text != NULL) {
            s = read_string(s, fields[index].text, fields[index].size);
            if (s == NULL) return JSON_BAD;
        } else if (strncmp(s, "true", 4U) == 0) {
            *fields[index].flag = true;
            s += 4;
        } else if (strncmp(s, "false", 5U) == 0) {
            *fields[index].flag = false;
            s += 5;
        } else {
            return JSON_BAD;
        }
        s = skip_ws(s);
        if (*s == ',') { s = skip_ws(s + 1); continue; }
        if (*s++ != '}') return JSON_BAD;
        return (*skip_ws(s) == '\0') ? JSON_OK : JSON_BAD;
    }
}

static int parse_or_fail(const char *argument, json_field_t *fields, size_t count,
                         char *output, size_t output_size)
{
    int result = (argument == NULL) ? JSON_BAD : parse_object(argument, fields, count);
    if (result == JSON_UNKNOWN_FIELD) return FAIL("invalid_field", "Unexpected field in request");
    if (result != JSON_OK) return FAIL("invalid_json", "Unable to parse JSON request");
    return 0;
}

/* ---- shared helpers ---- */

static int open_context(rb_context_t *context)
{
    return rb_context_init(context, WIFI_STATE_ROOT, WIFI_CONFIG_ROOT, wifi_system->rollback_apply, NULL);
}

static void rollback_now(rb_context_t *context)
{
    (void)rb_guard_check(context, (int64_t)time(NULL), true);
}

static int read_target(const rb_wifi_target_t *target, bool setting_password,
                       rb_wifi_section_t *section, char *output, size_t output_size)
{
    if (wifi_system->uci->read(NULL, target, section) != 0) return FAIL("uci_read_failed", "Unable to read wireless configuration");
    if (rb_wifi_section_check(target, section, setting_password) != 0) {
        return FAIL("target_not_supported", "Wireless section does not match the supported target");
    }
    return 0;
}

static bool hostapd_shows(const rb_wifi_target_t *target, const char *expected_ssid)
{
    char live[RB_WIFI_SSID_MAX + 1U];
    unsigned int waited = 0U;
    const struct timespec second = { 1, 0 };
    for (;;) {
        if ((wifi_system->live_ssid(target->section, live, sizeof(live)) == 0) &&
            (strcmp(live, expected_ssid) == 0)) return true;
        if (waited++ >= wifi_system->verify_seconds) return false;
        (void)nanosleep(&second, NULL);
    }
}

/* Appends formatted text at *used; -1 (and nothing more is written) if it does not fit. */
__attribute__((format(printf, 4, 5)))
static int append(char *buffer, size_t size, size_t *used, const char *format, ...)
{
    va_list arguments;
    int written;
    if (*used >= size) return -1;
    va_start(arguments, format);
    written = vsnprintf(buffer + *used, size - *used, format, arguments);
    va_end(arguments);
    if ((written < 0) || ((size_t)written >= (size - *used))) return -1;
    *used += (size_t)written;
    return 0;
}

/* JSON array of the target section names, e.g. ["rax0","ra0"]. */
static int append_targets(char *buffer, size_t size, size_t *used,
                          const rb_wifi_target_t *const *targets, size_t count)
{
    size_t index;
    if (append(buffer, size, used, "[") != 0) return -1;
    for (index = 0U; index < count; index++) {
        if (append(buffer, size, used, "%s\"%s\"", (index > 0U) ? "," : "", targets[index]->section) != 0) return -1;
    }
    return append(buffer, size, used, "]");
}

/* ---- tools ---- */

int router_tool_wifi_set_preview(const char *argument, char *output, size_t output_size)
{
    char target_name[32] = "";
    char ssid[128] = "";
    char password[128] = "";
    json_field_t fields[] = {
        { "target", target_name, sizeof(target_name), NULL, false },
        { "ssid", ssid, sizeof(ssid), NULL, false },
        { "password", password, sizeof(password), NULL, false }
    };
    const rb_wifi_target_t *targets[RB_WIFI_TARGETS_MAX];
    rb_wifi_section_t sections[RB_WIFI_TARGETS_MAX];
    rb_wifi_ssid_t baseline[RB_WIFI_TARGETS_MAX];
    rb_wifi_request_t request;
    rb_wifi_plan_t plan;
    rb_context_t context;
    char before[(RB_WIFI_SSID_MAX * 6U) + 1U];
    char after[(RB_WIFI_SSID_MAX * 6U) + 1U];
    char data[2048];
    size_t used = 0U;
    size_t count;
    size_t index;
    bool unchanged = true;
    int result;

    (void)memset(&request, 0, sizeof(request));
    (void)memset(&plan, 0, sizeof(plan));
    result = parse_or_fail(argument, fields, 3U, output, output_size);
    if (result != 0) goto done;
    count = fields[0].seen ? rb_wifi_targets_expand(target_name, targets, RB_WIFI_TARGETS_MAX) : 0U;
    if (count == 0U) { result = FAIL("invalid_target", "target must be all, rax0 or ra0"); goto done; }
    if (!fields[1].seen && !fields[2].seen) { result = FAIL("invalid_arguments", "Provide ssid, password or both"); goto done; }
    if (fields[1].seen && !rb_wifi_ssid_ok(ssid)) {
        result = FAIL("invalid_ssid", "SSID must be 1-32 printable ASCII characters without \" $ ` \\");
        goto done;
    }
    if (fields[2].seen && !rb_wifi_password_ok(password)) {
        result = FAIL("invalid_password", "Password must be 8-63 printable ASCII characters without \" $ ` \\");
        goto done;
    }
    /* Store the canonical name from the table, not the caller's text. */
    (void)snprintf(request.target, sizeof(request.target), "%s",
                   (count > 1U) ? RB_WIFI_TARGET_ALL : targets[0]->section);
    request.set_ssid = fields[1].seen;
    request.set_password = fields[2].seen;
    if (request.set_ssid) (void)memcpy(request.ssid, ssid, strlen(ssid) + 1U);              /* length checked above */
    if (request.set_password) (void)memcpy(request.password, password, strlen(password) + 1U);

    /* Every target must qualify, or nothing is planned. */
    for (index = 0U; index < count; index++) {
        result = read_target(targets[index], request.set_password, &sections[index], output, output_size);
        if (result != 0) goto done;
        (void)snprintf(baseline[index], sizeof(baseline[index]), "%s", sections[index].ssid);
        if (strcmp(sections[index].ssid, request.ssid) != 0) unchanged = false;
    }
    if (!request.set_password && unchanged) {
        result = FAIL("no_change", "SSID is already set to this value");
        goto done;
    }
    if (open_context(&context) != 0) { result = FAIL("backend_unavailable", "Unable to initialize context"); goto done; }
    result = rb_wifi_plan_create(&context, &request, baseline, count, (int64_t)time(NULL), &plan);
    rb_context_close(&context);
    if (result != 0) { result = FAIL("internal_error", "Unable to create plan"); goto done; }

    result = append(data, sizeof(data), &used,
                    "{\"plan_token\":\"%s\",\"health_token\":\"%s\",\"target\":\"%s\",\"targets\":",
                    plan.token, plan.health_token, request.target);
    if (result == 0) result = append_targets(data, sizeof(data), &used, targets, count);
    if (result == 0) result = append(data, sizeof(data), &used,
                                     ",\"plan_expires\":%lld,\"health_window_seconds\":%d,\"changes\":{\"ssid\":[",
                                     (long long)plan.expires, RB_WIFI_HEALTH_WINDOW_SECONDS);
    for (index = 0U; (result == 0) && (index < count); index++) {
        if ((tool_json_escape(sections[index].ssid, before, sizeof(before)) != TOOL_RESULT_OK) ||
            (tool_json_escape(request.set_ssid ? request.ssid : sections[index].ssid, after, sizeof(after)) != TOOL_RESULT_OK)) {
            result = -1;
        } else {
            result = append(data, sizeof(data), &used, "%s{\"target\":\"%s\",\"before\":\"%s\",\"after\":\"%s\"}",
                            (index > 0U) ? "," : "", targets[index]->section, before, after);
        }
    }
    if (result == 0) result = append(data, sizeof(data), &used, "],\"password_changed\":%s}}",
                                     request.set_password ? "true" : "false");
    result = (result != 0) ? FAIL("internal_error", "Unable to encode response")
                           : tool_print_success_json_to_buffer(data, output, output_size);
done:
    rb_wifi_secure_zero(password, sizeof(password));
    rb_wifi_secure_zero(&request, sizeof(request));
    rb_wifi_secure_zero(&plan, sizeof(plan));
    return result;
}

int router_tool_wifi_set_apply(const char *argument, char *output, size_t output_size)
{
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 2U] = "";
    bool confirmed = false;
    json_field_t fields[] = {
        { "plan_token", token, sizeof(token), NULL, false },
        { "confirmed", NULL, 0U, &confirmed, false }
    };
    const rb_wifi_target_t *targets[RB_WIFI_TARGETS_MAX];
    rb_wifi_section_t sections[RB_WIFI_TARGETS_MAX];
    rb_wifi_plan_t plan;
    rb_context_t context;
    rb_record_t record;
    int64_t now;
    int64_t deadline;
    char data[384];
    size_t used = 0U;
    size_t count;
    size_t index;
    int result;

    (void)memset(&plan, 0, sizeof(plan));
    result = parse_or_fail(argument, fields, 2U, output, output_size);
    if (result != 0) return result;
    if (!fields[0].seen || !fields[1].seen) return FAIL("invalid_arguments", "Missing required fields");
    if (!rb_network_plan_token_valid(token)) return FAIL("invalid_token", "Plan token invalid");
    if (!confirmed) return FAIL("not_confirmed", "Action not confirmed");
    if (open_context(&context) != 0) return FAIL("backend_unavailable", "Unable to initialize context");
    if ((rb_lock(&context) != 0) || (rb_load_current(&context, &record) == 0)) {
        rb_context_close(&context);   /* checked before the plan is used up */
        return FAIL("transaction_busy", "Another transaction is active");
    }

    now = (int64_t)time(NULL);
    if (rb_wifi_plan_take(&context, token, now, &plan) != 0) {
        result = (errno == ETIMEDOUT) ? FAIL("plan_expired", "Plan expired, run preview again")
               : (errno == EINVAL) ? FAIL("invalid_plan", "Token is not a Wi-Fi plan")
               : FAIL("not_found", "Plan not found or already used");
        goto close;
    }
    count = rb_wifi_targets_expand(plan.request.target, targets, RB_WIFI_TARGETS_MAX);
    if ((count == 0U) || (count != plan.target_count)) {   /* parse_plan already checked this */
        result = FAIL("invalid_plan", "Token is not a Wi-Fi plan");
        goto close;
    }
    for (index = 0U; index < count; index++) {
        result = read_target(targets[index], plan.request.set_password, &sections[index], output, output_size);
        if (result != 0) goto close;
        if (strcmp(sections[index].ssid, plan.baseline_ssid[index]) != 0) {
            result = FAIL("baseline_mismatch", "Wireless configuration changed since preview");
            goto close;
        }
    }
    deadline = now + RB_WIFI_HEALTH_WINDOW_SECONDS;
    /* The guard backs up the whole wireless file, so a rollback restores every target. */
    if (rb_guard_begin(&context, RB_SCOPE_WIRELESS, plan.token, plan.health_token, deadline) != 0) {
        result = FAIL("arm_failed", "Unable to start guarded transaction");
        goto close;
    }
    result = 0;
    for (index = 0U; (result == 0) && (index < count); index++) {
        if (wifi_system->uci->commit(NULL, targets[index], plan.request.set_ssid ? plan.request.ssid : NULL,
                                     plan.request.set_password ? plan.request.password : NULL,
                                     rb_wifi_uses_sae_password(&sections[index])) != 0) {
            result = FAIL("commit_failed", "Unable to write wireless configuration");
        }
    }
    if (result != 0) {
        /* reported below by the rollback */
    } else if ((rb_transition(&context, RB_STATE_COMMITTED) != 0) ||
               (rb_transition(&context, RB_STATE_APPLYING) != 0)) {
        result = FAIL("state_failed", "Unable to record transaction state");
    } else if (wifi_system->reload((count == 1U) ? targets[0]->radio : NULL, RB_WIFI_RELOAD_TIMEOUT_SECONDS) != 0) {
        result = FAIL("reload_failed", "Wi-Fi reload failed");
    } else {
        for (index = 0U; (result == 0) && (index < count); index++) {
            if (!hostapd_shows(targets[index], plan.request.set_ssid ? plan.request.ssid : plan.baseline_ssid[index])) {
                result = FAIL("verify_failed", "Access point is not broadcasting the expected SSID");
            }
        }
        if ((result == 0) && (rb_transition(&context, RB_STATE_PENDING_HEALTH_CONFIRMATION) != 0)) {
            result = FAIL("state_failed", "Unable to record transaction state");
        }
        if (result == 0) {
            if ((append(data, sizeof(data), &used,
                        "{\"status\":\"pending_health_confirmation\",\"target\":\"%s\",\"targets\":",
                        plan.request.target) != 0) ||
                (append_targets(data, sizeof(data), &used, targets, count) != 0) ||
                (append(data, sizeof(data), &used,
                        ",\"deadline\":%lld,\"ssid_verified\":true,"
                        "\"password_verified_by\":\"client_reconnect_and_health_confirm\"}",
                        (long long)deadline) != 0)) {
                result = FAIL("internal_error", "Unable to encode response");
            } else {
                result = tool_print_success_json_to_buffer(data, output, output_size);
            }
            goto close;
        }
    }
    rollback_now(&context);
close:
    rb_wifi_secure_zero(&plan, sizeof(plan));
    rb_context_close(&context);
    return result;
}

int router_tool_wifi_set_health_confirm(const char *argument, char *output, size_t output_size)
{
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 2U] = "";
    json_field_t fields[] = { { "health_token", token, sizeof(token), NULL, false } };
    rb_context_t context;
    rb_record_t record;
    int result;

    result = parse_or_fail(argument, fields, 1U, output, output_size);
    if (result != 0) return result;
    if (!fields[0].seen) return FAIL("invalid_arguments", "Missing required fields");
    if (!rb_network_plan_token_valid(token)) return FAIL("invalid_health_token", "Health token invalid");
    if (open_context(&context) != 0) return FAIL("backend_unavailable", "Unable to initialize context");
    if (rb_lock(&context) != 0) { rb_context_close(&context); return FAIL("transaction_busy", "Another transaction is active"); }
    if ((rb_load_current(&context, &record) != 0) || (record.scope != RB_SCOPE_WIRELESS)) {
        result = FAIL("health_confirmation_failed", "No pending Wi-Fi change");
    } else if (rb_guard_finalize_health(&context, token) == 0) {
        result = tool_print_success_json_to_buffer("{\"status\":\"confirmed\"}", output, output_size);
    } else if (errno == ETIMEDOUT) {
        rollback_now(&context);
        result = FAIL("health_confirmation_expired", "Health confirmation deadline expired");
    } else {
        result = FAIL("health_confirmation_failed", "Health confirmation rejected");
    }
    rb_context_close(&context);
    return result;
}
