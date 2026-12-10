#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "router_tool_api.h"

static void fail(const char *message, int line) { (void)fprintf(stderr, "apply test failure at %d: %s\n", line, message); exit(1); }
#define CHECK(x) do { if (!(x)) fail(#x, __LINE__); } while (0)

static void write_file(const char *path, const char *contents)
{
    FILE *file = fopen(path, "w");
    CHECK(file != NULL); CHECK(fprintf(file, "%s", contents) >= 0); CHECK(fclose(file) == 0);
}

static int noop_apply(rb_scope_t scope, void *private_data) { (void)scope; (void)private_data; return 0; }
static char latest_preview_health_token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];

static void preview_token(const char *request, char *token, size_t size)
{
    char output[8192]; const char *start; size_t length = 0U;
    CHECK(router_tool_network_set_preview(request, output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"diff\":{") != NULL);
    CHECK(strstr(output, "\"before\":") != NULL);
    CHECK(strstr(output, "\"after\":") != NULL);
    start = strstr(output, "plan_token\":\""); CHECK(start != NULL); start += strlen("plan_token\":\"");
    while ((start[length] != '\0') && (start[length] != '\"')) length++;
    CHECK((length > 0U) && (length < size)); (void)memcpy(token, start, length); token[length] = '\0';
    start = strstr(output, "health_token\":\""); CHECK(start != NULL); start += strlen("health_token\":\"");
    length = 0U; while ((start[length] != '\0') && (start[length] != '\"')) length++;
    CHECK(length == RB_NETWORK_PLAN_TOKEN_HEX_LEN);
    (void)memcpy(latest_preview_health_token, start, length);
    latest_preview_health_token[length] = '\0';
}

static int apply_token(const char *token, int confirmed, const char *suffix, char *output, size_t size)
{
    char request[512];
    int written = snprintf(request, sizeof(request), "{\"plan_token\":\"%s\",\"confirmed\":%s%s}", token, confirmed != 0 ? "true" : "false", suffix);
    CHECK((written > 0) && ((size_t)written < sizeof(request)));
    return router_tool_network_set_apply(request, output, size);
}

static int confirm_health(const char *token, char *output, size_t size)
{
    char request[256];
    int written = snprintf(request, sizeof(request), "{\"health_token\":\"%s\"}", token);
    CHECK((written > 0) && ((size_t)written < sizeof(request)));
    return router_tool_network_set_health_confirm(request, output, size);
}

static void no_mutation(void)
{
    const router_test_backend_t *state = router_test_backend_state();
    CHECK(state->uci_calls == 0U); CHECK(state->reload_calls == 0U); CHECK(state->rollback_calls == 0U);
}

static void finalize(const char *token)
{
    rb_context_t context; rb_record_t record;
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, noop_apply, NULL) == 0);
    CHECK(rb_guard_status(&context, token, &record) == 0);
    CHECK(record.state == RB_STATE_PENDING_HEALTH_CONFIRMATION);
    CHECK(rb_guard_finalize(&context, token) == 0);
    errno = 0; CHECK(rb_guard_status(&context, token, &record) != 0); CHECK(errno == ENOENT);
    rb_context_close(&context);
}

static const char dhcp_preview[] = "{\"interface\":\"lan\",\"proto\":\"dhcp\",\"ipaddr\":\"\",\"netmask\":\"\",\"gateway\":\"\"}";

static void valid_case(const char *name, const char *preview, const char *proto, const char *ip)
{
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U], output[8192]; const router_test_backend_t *state;
    router_test_backend_reset(); preview_token(preview, token, sizeof(token));
    CHECK(apply_token(token, 1, "", output, sizeof(output)) == 0);
    CHECK(strstr(output, "pending_health_confirmation") != NULL);
    state = router_test_backend_state();
    CHECK(state->uci_calls == 1U); CHECK(state->reload_calls == 1U); CHECK(state->rollback_calls == 0U);
    CHECK(strcmp(state->applied_request.proto, proto) == 0); CHECK(strcmp(state->applied_request.ipaddr, ip) == 0);
    CHECK(strcmp(state->applied_request.interface, "lan") == 0);
    CHECK(strcmp(state->events, "backup,staged,commit,committed,applying,apply,pending") == 0);
    (void)printf("%s apply rc=0 out=%s\n", name, output); finalize(token);
}

static void rejected_cases(void)
{
    static const char expired_token[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U], output[8192], path[512];
    router_test_backend_reset(); preview_token(dhcp_preview, token, sizeof(token));
    CHECK(apply_token(token, 0, "", output, sizeof(output)) != 0); no_mutation();
    CHECK(apply_token(token, 1, ",\"extra\":\"x\"", output, sizeof(output)) != 0); no_mutation();
    CHECK(apply_token("bad", 1, "", output, sizeof(output)) != 0); no_mutation();
    CHECK(snprintf(path, sizeof(path), "%s/plans/%s", ROUTER_AGENT_TEST_STATE_ROOT, expired_token) > 0);
    write_file(path, "version=1\nscope=network\nstate=unused\ncreated_at=1\ndeadline=2\ninterface=lan\nproto=dhcp\nipaddr=\nnetmask=\ngateway=\n");
    CHECK(apply_token(expired_token, 1, "", output, sizeof(output)) != 0); no_mutation();
    CHECK(apply_token(token, 1, "", output, sizeof(output)) == 0); finalize(token);
    router_test_backend_reset(); CHECK(apply_token(token, 1, "", output, sizeof(output)) != 0); no_mutation();
}

static void failure_case(int uci_failure)
{
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U], output[8192]; const router_test_backend_t *state;
    router_test_backend_reset(); preview_token(dhcp_preview, token, sizeof(token));
    if (uci_failure != 0) router_test_backend_fail_uci(-1); else router_test_backend_fail_reload(-1);
    CHECK(apply_token(token, 1, "", output, sizeof(output)) != 0);
    state = router_test_backend_state(); CHECK(state->uci_calls == 1U); CHECK(state->rollback_calls == 1U);
    CHECK(state->reload_calls == (uci_failure != 0 ? 0U : 1U));
    if (uci_failure != 0) CHECK(strcmp(state->events, "backup,staged,commit,rollback") == 0);
    else CHECK(strcmp(state->events, "backup,staged,commit,committed,applying,apply,rollback") == 0);
}

static void baseline_mismatch_case(void)
{
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U], output[8192];
    rb_network_request_t changed = {"lan", "static", "192.168.9.1", "255.255.255.0", ""};
    router_test_backend_reset();
    preview_token(dhcp_preview, token, sizeof(token));
    router_test_backend_set_current(&changed);
    CHECK(apply_token(token, 1, "", output, sizeof(output)) != 0);
    CHECK(strstr(output, "baseline_mismatch") != NULL);
    no_mutation();
}

static void health_confirmation_cases(void)
{
    char plan[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char health[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char output[8192];
    char path[512];
    rb_context_t context;
    rb_record_t record;
    const router_test_backend_t *state;

    router_test_backend_reset();
    preview_token(dhcp_preview, plan, sizeof(plan));
    CHECK(apply_token(plan, 1, "", output, sizeof(output)) == 0);
    (void)snprintf(health, sizeof(health), "%s", latest_preview_health_token);
    CHECK(strcmp(plan, health) != 0);
    CHECK(confirm_health("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", output, sizeof(output)) != 0);
    CHECK(strstr(output, "health_confirmation_failed") != NULL);
    CHECK(confirm_health(health, output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"confirmed\"") != NULL);
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, noop_apply, NULL) == 0);
    errno = 0;
    CHECK(rb_guard_status(&context, plan, &record) != 0);
    CHECK(errno == ENOENT);
    rb_context_close(&context);

    router_test_backend_reset();
    preview_token(dhcp_preview, plan, sizeof(plan));
    CHECK(apply_token(plan, 1, "", output, sizeof(output)) == 0);
    (void)snprintf(health, sizeof(health), "%s", latest_preview_health_token);
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, noop_apply, NULL) == 0);
    CHECK(rb_guard_status(&context, plan, &record) == 0);
    rb_context_close(&context);
    CHECK(snprintf(path, sizeof(path), "%s/transactions/pending/pending.record", ROUTER_AGENT_TEST_STATE_ROOT) > 0);
    {
        char expired[512];
        int written = snprintf(expired, sizeof(expired),
            "version=2\nid=%s\nscope=network\nstate=pending_health_confirmation\ndeadline=1\nplan_token=%s\nhealth_token=%s\n",
            record.id, plan, health);
        CHECK((written > 0) && ((size_t)written < sizeof(expired)));
        write_file(path, expired);
    }
    CHECK(confirm_health(health, output, sizeof(output)) != 0);
    CHECK(strstr(output, "health_confirmation_expired") != NULL);
    state = router_test_backend_state();
    CHECK(state->rollback_calls == 1U);
}

int main(void)
{
    char path[512];
    CHECK(snprintf(path, sizeof(path), "%s/network", ROUTER_AGENT_TEST_CONFIG_ROOT) > 0);
    write_file(path, "config interface 'lan'\n\toption proto 'dhcp'\n");
    rejected_cases(); baseline_mismatch_case(); failure_case(1); failure_case(0);
    valid_case("valid_static", "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"192.168.1.5\",\"netmask\":\"255.255.255.0\",\"gateway\":\"192.168.1.1\"}", "static", "192.168.1.5");
    valid_case("valid_dhcp", dhcp_preview, "dhcp", "");
    health_confirmation_cases();
    puts("apply host tests passed"); return 0;
}
