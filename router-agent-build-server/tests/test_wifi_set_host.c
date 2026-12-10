#define _POSIX_C_SOURCE 200809L
/* Host test of the three Wi-Fi tools with a fake system (mock): the fake UCI is a
 * small key=value file in the test config root, so rollback restores it for real. */
#include "router_tool_api.h"
#include "rollback/rollback.h"
#include "rollback/wifi_plan.h"
#include "rollback/wifi_uci.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void fail(const char *message, int line) { (void)fprintf(stderr, "wifi set test failure at %d: %s\n", line, message); exit(1); }
#define CHECK(x) do { if (!(x)) fail(#x, __LINE__); } while (0)

static struct {
    rb_wifi_section_t fixed;
    char live[RB_WIFI_SSID_MAX + 1U];
    char radio[16];
    unsigned int reloads;
    unsigned int rollbacks;
    int reload_result;
    int hostapd_stuck;
} fake;

static void config_path(char *path, size_t size)
{
    (void)snprintf(path, size, "%s/wireless", ROUTER_AGENT_TEST_CONFIG_ROOT);
}

static void write_config(const char *ssid, const char *key, const char *sae_password)
{
    char path[256];
    FILE *file;
    config_path(path, sizeof(path));
    file = fopen(path, "w");
    CHECK(file != NULL);
    CHECK(fprintf(file, "ssid=%s\nkey=%s\nsae_password=%s\n", ssid, key, sae_password) > 0);
    CHECK(fclose(file) == 0);
}

static void config_value(const char *name, char *out, size_t size)
{
    char path[256];
    char line[160];
    size_t length = strlen(name);
    FILE *file;
    config_path(path, sizeof(path));
    file = fopen(path, "r");
    CHECK(file != NULL);
    out[0] = '\0';
    while (fgets(line, sizeof(line), file) != NULL) {
        if ((strncmp(line, name, length) == 0) && (line[length] == '=')) {
            line[strcspn(line, "\n")] = '\0';
            (void)snprintf(out, size, "%s", line + length + 1U);
        }
    }
    (void)fclose(file);
}

static int fake_read(void *private_data, const rb_wifi_target_t *target, rb_wifi_section_t *out)
{
    (void)private_data; (void)target;
    *out = fake.fixed;
    config_value("ssid", out->ssid, sizeof(out->ssid));
    return 0;
}

static int fake_commit(void *private_data, const rb_wifi_target_t *target, const char *ssid,
                       const char *password, bool set_sae_password)
{
    char old_ssid[64], old_key[80], old_sae[80];
    (void)private_data; (void)target;
    config_value("ssid", old_ssid, sizeof(old_ssid));
    config_value("key", old_key, sizeof(old_key));
    config_value("sae_password", old_sae, sizeof(old_sae));
    write_config(ssid != NULL ? ssid : old_ssid, password != NULL ? password : old_key,
                 ((password != NULL) && set_sae_password) ? password : old_sae);
    return 0;
}

static int fake_reload(const char *radio, unsigned int timeout_seconds)
{
    (void)timeout_seconds;
    fake.reloads++;
    (void)snprintf(fake.radio, sizeof(fake.radio), "%s", radio != NULL ? radio : "(all)");
    if (fake.reload_result != 0) return fake.reload_result;
    if (fake.hostapd_stuck == 0) config_value("ssid", fake.live, sizeof(fake.live));
    return 0;
}

static int fake_live_ssid(const char *ifname, char *out, size_t size)
{
    (void)ifname;
    (void)snprintf(out, size, "%s", fake.live);
    return 0;
}

static int fake_rollback_apply(rb_scope_t scope, void *private_data)
{
    (void)scope; (void)private_data;
    fake.rollbacks++;
    config_value("ssid", fake.live, sizeof(fake.live));
    return 0;
}

static const rb_wifi_uci_ops_t fake_uci = { fake_read, fake_commit };
const rb_wifi_system_t router_wifi_test_system = { &fake_uci, fake_reload, fake_live_ssid, fake_rollback_apply, 0U };

/* ---- helpers ---- */

static void expect_error(const char *output, const char *code)
{
    char needle[96];
    (void)snprintf(needle, sizeof(needle), "\"code\":\"%s\"", code);
    if (strstr(output, needle) == NULL) { (void)fprintf(stderr, "expected %s, got %s", code, output); }
    CHECK(strstr(output, needle) != NULL);
}

static void json_string(const char *output, const char *key, char *out, size_t size)
{
    char needle[64];
    const char *start;
    size_t length = 0U;
    (void)snprintf(needle, sizeof(needle), "\"%s\":\"", key);
    start = strstr(output, needle);
    CHECK(start != NULL);
    start += strlen(needle);
    while ((start[length] != '"') && (start[length] != '\0')) length++;
    CHECK(length < size);
    (void)memcpy(out, start, length);
    out[length] = '\0';
}

static void preview(const char *request, char *plan_token, char *health_token, char *output, size_t size)
{
    CHECK(router_tool_wifi_set_preview(request, output, size) == 0);
    CHECK(strstr(output, "\"status\":\"ok\"") != NULL);
    json_string(output, "plan_token", plan_token, RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U);
    json_string(output, "health_token", health_token, RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U);
}

static int apply(const char *token, const char *confirmed, char *output, size_t size)
{
    char request[256];
    (void)snprintf(request, sizeof(request), "{\"plan_token\":\"%s\",\"confirmed\":%s}", token, confirmed);
    return router_tool_wifi_set_apply(request, output, size);
}

static int confirm(const char *token, char *output, size_t size)
{
    char request[160];
    (void)snprintf(request, sizeof(request), "{\"health_token\":\"%s\"}", token);
    return router_tool_wifi_set_health_confirm(request, output, size);
}

static void expect_config(const char *ssid, const char *key, const char *sae_password)
{
    char value[80];
    config_value("ssid", value, sizeof(value)); CHECK(strcmp(value, ssid) == 0);
    config_value("key", value, sizeof(value)); CHECK(strcmp(value, key) == 0);
    config_value("sae_password", value, sizeof(value)); CHECK(strcmp(value, sae_password) == 0);
}

static void preview_error(const char *request, const char *code)
{
    char output[2048];
    CHECK(router_tool_wifi_set_preview(request, output, sizeof(output)) != 0);
    expect_error(output, code);
}

int main(void)
{
    char output[2048];
    char plan[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char health[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char other[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char other_health[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char path[256];
    FILE *file;
    rb_context_t context;
    rb_record_t record;

    const rb_wifi_section_t board = { "MT7993_1_1", "ap", "0", "psk2+ccmp", "1", "" };
    fake.fixed = board;
    write_config("Oneai-test", "oldpass123", "oldpass123");
    (void)snprintf(fake.live, sizeof(fake.live), "Oneai-test");

    /* 1. Bad input never touches the system. */
    preview_error("not json", "invalid_json");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"abc\",\"extra\":\"x\"}", "invalid_field");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"a\\\"b\"}", "invalid_json");
    preview_error("{\"target\":\"rax0\",\"target\":\"rax0\",\"ssid\":\"abc\"}", "invalid_json");
    preview_error("{\"target\":\"ra2\",\"ssid\":\"abc\"}", "invalid_target");
    preview_error("{\"target\":\"apclix0\",\"ssid\":\"abc\"}", "invalid_target");
    preview_error("{\"target\":\"rax0\"}", "invalid_arguments");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"a$(reboot)\"}", "invalid_ssid");
    preview_error("{\"target\":\"rax0\",\"password\":\"short\"}", "invalid_password");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"Oneai-test\"}", "no_change");
    fake.fixed.mode[0] = 's'; fake.fixed.mode[1] = 't'; fake.fixed.mode[2] = 'a';
    preview_error("{\"target\":\"rax0\",\"ssid\":\"abc\"}", "target_not_supported");
    fake.fixed = board;
    CHECK(fake.reloads == 0U && fake.rollbacks == 0U);
    expect_config("Oneai-test", "oldpass123", "oldpass123");

    /* 2. Preview shows the SSID change but never the password. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Oneai-new\",\"password\":\"newpass 2024\"}", plan, health, output, sizeof(output));
    CHECK(strstr(output, "\"before\":\"Oneai-test\",\"after\":\"Oneai-new\"") != NULL);
    CHECK(strstr(output, "\"password_changed\":true") != NULL);
    CHECK(strstr(output, "\"health_window_seconds\":180") != NULL);
    CHECK(strstr(output, "newpass") == NULL);
    expect_config("Oneai-test", "oldpass123", "oldpass123");

    /* 3. Apply refuses unconfirmed, malformed and unknown tokens. */
    CHECK(apply(plan, "false", output, sizeof(output)) != 0); expect_error(output, "not_confirmed");
    CHECK(apply("abc", "true", output, sizeof(output)) != 0); expect_error(output, "invalid_token");
    CHECK(rb_plan_new_token(other, sizeof(other)) == 0);
    CHECK(apply(other, "true", output, sizeof(output)) != 0); expect_error(output, "not_found");
    CHECK(fake.reloads == 0U);

    /* 4. Apply: ssid + key + sae_password written, only rax0's radio reloaded. */
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"status\":\"pending_health_confirmation\"") != NULL);
    CHECK(strstr(output, "\"ssid_verified\":true") != NULL);
    CHECK(strstr(output, "newpass") == NULL);
    expect_config("Oneai-new", "newpass 2024", "newpass 2024");
    CHECK(fake.reloads == 1U && strcmp(fake.radio, "MT7993.1.1") == 0);
    (void)snprintf(path, sizeof(path), "%s/plans/%s", ROUTER_AGENT_TEST_STATE_ROOT, plan);
    file = fopen(path, "r");
    CHECK(file == NULL);                                  /* plan with the password is gone */
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, fake_rollback_apply, NULL) == 0);
    CHECK(rb_load_current(&context, &record) == 0);
    CHECK(record.scope == RB_SCOPE_WIRELESS && record.state == RB_STATE_PENDING_HEALTH_CONFIRMATION);
    CHECK(record.deadline > (int64_t)time(NULL) && record.deadline <= (int64_t)time(NULL) + RB_WIFI_HEALTH_WINDOW_SECONDS);
    rb_context_close(&context);

    /* 5. While pending: a second apply is refused without using up its plan. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Second\"}", other, other_health, output, sizeof(output));
    CHECK(apply(other, "true", output, sizeof(output)) != 0); expect_error(output, "transaction_busy");

    /* 6. Health confirm: wrong token refused, right token confirms once. */
    CHECK(confirm(other, output, sizeof(output)) != 0); expect_error(output, "health_confirmation_failed");
    CHECK(confirm(health, output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"status\":\"confirmed\"") != NULL);
    CHECK(confirm(health, output, sizeof(output)) != 0); expect_error(output, "health_confirmation_failed");
    CHECK(fake.rollbacks == 0U);

    /* The plan refused while busy was not used up: it still applies now. */
    CHECK(apply(other, "true", output, sizeof(output)) == 0);
    CHECK(confirm(other_health, output, sizeof(output)) == 0);
    expect_config("Second", "newpass 2024", "newpass 2024");

    /* 7. Reload failure rolls back at once. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Fail-net\"}", plan, health, output, sizeof(output));
    fake.reload_result = -1;
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "reload_failed");
    fake.reload_result = 0;
    expect_config("Second", "newpass 2024", "newpass 2024");
    CHECK(fake.rollbacks == 1U);

    /* 8. hostapd still shows the old SSID: not trusted, rolled back. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Stuck-net\"}", plan, health, output, sizeof(output));
    fake.hostapd_stuck = 1;
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "verify_failed");
    fake.hostapd_stuck = 0;
    expect_config("Second", "newpass 2024", "newpass 2024");
    CHECK(fake.rollbacks == 2U && strcmp(fake.live, "Second") == 0);

    /* 9. Password only with sae=0: key changes, sae_password does not; no health
     *    confirm before the deadline -> the guard restores the old password. */
    (void)snprintf(fake.fixed.sae, sizeof(fake.fixed.sae), "0");
    preview("{\"target\":\"rax0\",\"password\":\"third pass 9\"}", plan, health, output, sizeof(output));
    CHECK(strstr(output, "\"before\":\"Second\",\"after\":\"Second\"") != NULL);
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    expect_config("Second", "third pass 9", "newpass 2024");
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, fake_rollback_apply, NULL) == 0);
    CHECK(rb_lock(&context) == 0);
    CHECK(rb_guard_check(&context, (int64_t)time(NULL) + RB_WIFI_HEALTH_WINDOW_SECONDS + 1, false) == 1);
    rb_context_close(&context);
    expect_config("Second", "newpass 2024", "newpass 2024");
    CHECK(confirm(health, output, sizeof(output)) != 0); expect_error(output, "health_confirmation_failed");
    fake.fixed = board;

    /* 10. Config changed between preview and apply. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Late\"}", plan, health, output, sizeof(output));
    write_config("Edited", "newpass 2024", "newpass 2024");
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "baseline_mismatch");
    expect_config("Edited", "newpass 2024", "newpass 2024");

    /* 11. A pending LAN change cannot be confirmed through the Wi-Fi tool. */
    (void)snprintf(path, sizeof(path), "%s/network", ROUTER_AGENT_TEST_CONFIG_ROOT);
    file = fopen(path, "w"); CHECK(file != NULL); (void)fputs("lan\n", file); (void)fclose(file);
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, fake_rollback_apply, NULL) == 0);
    CHECK(rb_plan_new_token(plan, sizeof(plan)) == 0 && rb_plan_new_token(health, sizeof(health)) == 0);
    CHECK(rb_guard_begin(&context, RB_SCOPE_NETWORK, plan, health, (int64_t)time(NULL) + 100) == 0);
    rb_context_close(&context);
    CHECK(confirm(health, output, sizeof(output)) != 0); expect_error(output, "health_confirmation_failed");
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, fake_rollback_apply, NULL) == 0);
    CHECK(rb_lock(&context) == 0 && rb_guard_check(&context, 0, true) == 1);
    rb_context_close(&context);

    puts("test_wifi_set_host: OK");
    return 0;
}
