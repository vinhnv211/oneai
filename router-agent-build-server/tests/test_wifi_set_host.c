#define _POSIX_C_SOURCE 200809L
/* Host test of the three Wi-Fi tools with a fake system (mock): the fake UCI is a
 * small "<section>.<option>=value" file in the test config root holding rax0 and
 * ra0, so rollback restores both sections for real. */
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

enum { RAX0 = 0, RA0 = 1, SECTIONS = 2 };
static const char *const section_names[SECTIONS] = { "rax0", "ra0" };

typedef struct {
    char ssid[RB_WIFI_SSID_MAX + 1U];
    char key[80];
    char sae_password[80];
} fake_config_t;

static struct {
    rb_wifi_section_t fixed[SECTIONS];
    char live[SECTIONS][RB_WIFI_SSID_MAX + 1U];
    char radio[16];
    unsigned int reloads;
    unsigned int rollbacks;
    int reload_result;
    unsigned int hostapd_stuck;   /* bit per section: hostapd keeps the old SSID */
    unsigned int commit_fails;    /* bit per section: UCI commit fails */
} fake;

static int section_index(const char *section)
{
    int index;
    for (index = 0; index < SECTIONS; index++) {
        if (strcmp(section_names[index], section) == 0) return index;
    }
    fail("unknown section", __LINE__);
    return -1;
}

static void config_path(char *path, size_t size)
{
    (void)snprintf(path, size, "%s/wireless", ROUTER_AGENT_TEST_CONFIG_ROOT);
}

static void load_config(fake_config_t config[SECTIONS])
{
    char path[256];
    char line[200];
    FILE *file;
    (void)memset(config, 0, sizeof(fake_config_t) * SECTIONS);
    config_path(path, sizeof(path));
    file = fopen(path, "r");
    CHECK(file != NULL);
    while (fgets(line, sizeof(line), file) != NULL) {
        char *dot = strchr(line, '.');
        char *equals = strchr(line, '=');
        int index;
        CHECK((dot != NULL) && (equals != NULL) && (dot < equals));
        line[strcspn(line, "\n")] = '\0';
        *dot = '\0';
        *equals = '\0';
        index = section_index(line);
        if (strcmp(dot + 1, "ssid") == 0) (void)snprintf(config[index].ssid, sizeof(config[index].ssid), "%s", equals + 1);
        else if (strcmp(dot + 1, "key") == 0) (void)snprintf(config[index].key, sizeof(config[index].key), "%s", equals + 1);
        else if (strcmp(dot + 1, "sae_password") == 0) (void)snprintf(config[index].sae_password, sizeof(config[index].sae_password), "%s", equals + 1);
        else fail("unknown option", __LINE__);
    }
    (void)fclose(file);
}

static void store_config(const fake_config_t config[SECTIONS])
{
    char path[256];
    FILE *file;
    int index;
    config_path(path, sizeof(path));
    file = fopen(path, "w");
    CHECK(file != NULL);
    for (index = 0; index < SECTIONS; index++) {
        CHECK(fprintf(file, "%s.ssid=%s\n%s.key=%s\n%s.sae_password=%s\n",
                      section_names[index], config[index].ssid, section_names[index], config[index].key,
                      section_names[index], config[index].sae_password) > 0);
    }
    CHECK(fclose(file) == 0);
}

static void write_section(int index, const char *ssid, const char *key, const char *sae_password)
{
    fake_config_t config[SECTIONS];
    load_config(config);
    (void)snprintf(config[index].ssid, sizeof(config[index].ssid), "%s", ssid);
    (void)snprintf(config[index].key, sizeof(config[index].key), "%s", key);
    (void)snprintf(config[index].sae_password, sizeof(config[index].sae_password), "%s", sae_password);
    store_config(config);
}

static void live_from_config(void)
{
    fake_config_t config[SECTIONS];
    int index;
    load_config(config);
    for (index = 0; index < SECTIONS; index++) {
        (void)snprintf(fake.live[index], sizeof(fake.live[index]), "%s", config[index].ssid);
    }
}

static int fake_read(void *private_data, const rb_wifi_target_t *target, rb_wifi_section_t *out)
{
    fake_config_t config[SECTIONS];
    int index = section_index(target->section);
    (void)private_data;
    load_config(config);
    *out = fake.fixed[index];
    (void)snprintf(out->ssid, sizeof(out->ssid), "%s", config[index].ssid);
    return 0;
}

static int fake_commit(void *private_data, const rb_wifi_target_t *target, const char *ssid,
                       const char *password, bool set_sae_password)
{
    fake_config_t config[SECTIONS];
    int index = section_index(target->section);
    (void)private_data;
    if ((fake.commit_fails & (1U << index)) != 0U) return -1;
    load_config(config);
    if (ssid != NULL) (void)snprintf(config[index].ssid, sizeof(config[index].ssid), "%s", ssid);
    if (password != NULL) (void)snprintf(config[index].key, sizeof(config[index].key), "%s", password);
    if ((password != NULL) && set_sae_password) {
        (void)snprintf(config[index].sae_password, sizeof(config[index].sae_password), "%s", password);
    }
    store_config(config);
    return 0;
}

static int fake_reload(const char *radio, unsigned int timeout_seconds)
{
    fake_config_t config[SECTIONS];
    int index;
    (void)timeout_seconds;
    fake.reloads++;
    (void)snprintf(fake.radio, sizeof(fake.radio), "%s", radio != NULL ? radio : "(all)");
    if (fake.reload_result != 0) return fake.reload_result;
    load_config(config);
    for (index = 0; index < SECTIONS; index++) {
        const rb_wifi_target_t *target = rb_wifi_target_find(section_names[index]);
        bool reloaded = (radio == NULL) || (strcmp(radio, target->radio) == 0);
        if (reloaded && ((fake.hostapd_stuck & (1U << index)) == 0U)) {
            (void)snprintf(fake.live[index], sizeof(fake.live[index]), "%s", config[index].ssid);
        }
    }
    return 0;
}

static int fake_live_ssid(const char *ifname, char *out, size_t size)
{
    (void)snprintf(out, size, "%s", fake.live[section_index(ifname)]);
    return 0;
}

static int fake_rollback_apply(rb_scope_t scope, void *private_data)
{
    (void)scope; (void)private_data;
    fake.rollbacks++;
    live_from_config();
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

static void expect_config_at(int line, int index, const char *ssid, const char *key, const char *sae_password)
{
    fake_config_t config[SECTIONS];
    load_config(config);
    if ((strcmp(config[index].ssid, ssid) != 0) || (strcmp(config[index].key, key) != 0) ||
        (strcmp(config[index].sae_password, sae_password) != 0)) {
        (void)fprintf(stderr, "%s: got ssid=%s key=%s sae=%s\n", section_names[index],
                      config[index].ssid, config[index].key, config[index].sae_password);
        fail("unexpected config", line);
    }
}
#define expect_config(index, ssid, key, sae) expect_config_at(__LINE__, (index), (ssid), (key), (sae))

static void preview_error(const char *request, const char *code)
{
    char output[2048];
    CHECK(router_tool_wifi_set_preview(request, output, sizeof(output)) != 0);
    expect_error(output, code);
}

static void expire_pending(void)
{
    rb_context_t context;
    CHECK(rb_context_init(&context, ROUTER_AGENT_TEST_STATE_ROOT, ROUTER_AGENT_TEST_CONFIG_ROOT, fake_rollback_apply, NULL) == 0);
    CHECK(rb_lock(&context) == 0);
    CHECK(rb_guard_check(&context, (int64_t)time(NULL) + RB_WIFI_HEALTH_WINDOW_SECONDS + 1, false) == 1);
    rb_context_close(&context);
}

/* The two sections the all-band tests start from: different SSIDs and passwords. */
static void reset_both(void)
{
    write_section(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    write_section(RA0, "Band-24g", "pass-24g-1", "");
    live_from_config();
}

int main(void)
{
    char output[2048];
    char plan[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char health[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char other[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char other_health[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char path[256];
    unsigned int reloads;
    unsigned int rollbacks;
    FILE *file;
    rb_context_t context;
    rb_record_t record;

    /* rax0 uses SAE (sae_password follows key), ra0 does not. */
    const rb_wifi_section_t board_rax0 = { "MT7993_1_1", "ap", "0", "psk2+ccmp", "1", "" };
    const rb_wifi_section_t board_ra0 = { "MT7993_1_2", "ap", "0", "psk2+ccmp", "0", "" };
    fake.fixed[RAX0] = board_rax0;
    fake.fixed[RA0] = board_ra0;
    config_path(path, sizeof(path));
    file = fopen(path, "w");                              /* empty file for load_config() */
    CHECK(file != NULL && fclose(file) == 0);
    write_section(RAX0, "Oneai-test", "oldpass123", "oldpass123");
    write_section(RA0, "Oneai-24", "oldpass24x", "");
    live_from_config();

    /* ================= single band (rax0); ra0 must never change ================= */

    /* 1. Bad input never touches the system. */
    preview_error("not json", "invalid_json");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"abc\",\"extra\":\"x\"}", "invalid_field");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"a\\\"b\"}", "invalid_json");
    preview_error("{\"target\":\"rax0\",\"target\":\"rax0\",\"ssid\":\"abc\"}", "invalid_json");
    preview_error("{\"target\":\"ra2\",\"ssid\":\"abc\"}", "invalid_target");
    preview_error("{\"target\":\"apclix0\",\"ssid\":\"abc\"}", "invalid_target");
    preview_error("{\"target\":\"ALL\",\"ssid\":\"abc\"}", "invalid_target");
    preview_error("{\"ssid\":\"abc\"}", "invalid_target");
    preview_error("{\"target\":\"rax0\"}", "invalid_arguments");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"a$(reboot)\"}", "invalid_ssid");
    preview_error("{\"target\":\"rax0\",\"password\":\"short\"}", "invalid_password");
    preview_error("{\"target\":\"rax0\",\"ssid\":\"Oneai-test\"}", "no_change");
    fake.fixed[RAX0].mode[0] = 's'; fake.fixed[RAX0].mode[1] = 't'; fake.fixed[RAX0].mode[2] = 'a';
    preview_error("{\"target\":\"rax0\",\"ssid\":\"abc\"}", "target_not_supported");
    fake.fixed[RAX0] = board_rax0;
    CHECK(fake.reloads == 0U && fake.rollbacks == 0U);
    expect_config(RAX0, "Oneai-test", "oldpass123", "oldpass123");
    expect_config(RA0, "Oneai-24", "oldpass24x", "");

    /* 2. Preview shows the SSID change but never the password. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Oneai-new\",\"password\":\"newpass 2024\"}", plan, health, output, sizeof(output));
    CHECK(strstr(output, "\"target\":\"rax0\",\"targets\":[\"rax0\"]") != NULL);
    CHECK(strstr(output, "\"ssid\":[{\"target\":\"rax0\",\"before\":\"Oneai-test\",\"after\":\"Oneai-new\"}]") != NULL);
    CHECK(strstr(output, "\"password_changed\":true") != NULL);
    CHECK(strstr(output, "\"health_window_seconds\":180") != NULL);
    CHECK(strstr(output, "newpass") == NULL);
    expect_config(RAX0, "Oneai-test", "oldpass123", "oldpass123");

    /* 3. Apply refuses unconfirmed, malformed and unknown tokens. */
    CHECK(apply(plan, "false", output, sizeof(output)) != 0); expect_error(output, "not_confirmed");
    CHECK(apply("abc", "true", output, sizeof(output)) != 0); expect_error(output, "invalid_token");
    CHECK(rb_plan_new_token(other, sizeof(other)) == 0);
    CHECK(apply(other, "true", output, sizeof(output)) != 0); expect_error(output, "not_found");
    CHECK(fake.reloads == 0U);

    /* 4. Apply: ssid + key + sae_password written, only rax0's radio reloaded. */
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"status\":\"pending_health_confirmation\"") != NULL);
    CHECK(strstr(output, "\"target\":\"rax0\",\"targets\":[\"rax0\"]") != NULL);
    CHECK(strstr(output, "\"ssid_verified\":true") != NULL);
    CHECK(strstr(output, "newpass") == NULL);
    expect_config(RAX0, "Oneai-new", "newpass 2024", "newpass 2024");
    expect_config(RA0, "Oneai-24", "oldpass24x", "");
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
    expect_config(RAX0, "Second", "newpass 2024", "newpass 2024");

    /* 7. Reload failure rolls back at once. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Fail-net\"}", plan, health, output, sizeof(output));
    fake.reload_result = -1;
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "reload_failed");
    fake.reload_result = 0;
    expect_config(RAX0, "Second", "newpass 2024", "newpass 2024");
    CHECK(fake.rollbacks == 1U);

    /* 8. hostapd still shows the old SSID: not trusted, rolled back. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Stuck-net\"}", plan, health, output, sizeof(output));
    fake.hostapd_stuck = 1U << RAX0;
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "verify_failed");
    fake.hostapd_stuck = 0U;
    expect_config(RAX0, "Second", "newpass 2024", "newpass 2024");
    CHECK(fake.rollbacks == 2U && strcmp(fake.live[RAX0], "Second") == 0);

    /* 9. Password only with sae=0: key changes, sae_password does not; no health
     *    confirm before the deadline -> the guard restores the old password. */
    (void)snprintf(fake.fixed[RAX0].sae, sizeof(fake.fixed[RAX0].sae), "0");
    preview("{\"target\":\"rax0\",\"password\":\"third pass 9\"}", plan, health, output, sizeof(output));
    CHECK(strstr(output, "\"before\":\"Second\",\"after\":\"Second\"") != NULL);
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    expect_config(RAX0, "Second", "third pass 9", "newpass 2024");
    expire_pending();
    expect_config(RAX0, "Second", "newpass 2024", "newpass 2024");
    CHECK(confirm(health, output, sizeof(output)) != 0); expect_error(output, "health_confirmation_failed");
    fake.fixed[RAX0] = board_rax0;

    /* 10. Config changed between preview and apply. */
    preview("{\"target\":\"rax0\",\"ssid\":\"Late\"}", plan, health, output, sizeof(output));
    write_section(RAX0, "Edited", "newpass 2024", "newpass 2024");
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "baseline_mismatch");
    expect_config(RAX0, "Edited", "newpass 2024", "newpass 2024");
    expect_config(RA0, "Oneai-24", "oldpass24x", "");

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

    /* 12. Single band ra0 (no SAE): only ra0 and its own radio. */
    reset_both();
    preview("{\"target\":\"ra0\",\"password\":\"only-24g-pass\"}", plan, health, output, sizeof(output));
    reloads = fake.reloads;
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    CHECK(fake.reloads == reloads + 1U && strcmp(fake.radio, "MT7993.1.2") == 0);
    expect_config(RA0, "Band-24g", "only-24g-pass", "");
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    CHECK(confirm(health, output, sizeof(output)) == 0);

    /* ======================= target "all": rax0 and ra0 together ======================= */

    /* 13. One band not eligible: nothing planned, nothing touched. */
    reset_both();
    reloads = fake.reloads;
    fake.fixed[RA0].disabled[0] = '1';
    preview_error("{\"target\":\"all\",\"ssid\":\"Unified\"}", "target_not_supported");
    fake.fixed[RA0] = board_ra0;
    (void)snprintf(fake.fixed[RA0].encryption, sizeof(fake.fixed[RA0].encryption), "none");
    preview_error("{\"target\":\"all\",\"password\":\"unified pass 1\"}", "target_not_supported");
    fake.fixed[RA0] = board_ra0;
    CHECK(fake.reloads == reloads);
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Band-24g", "pass-24g-1", "");

    /* 14. no_change only when both bands already have the SSID. */
    write_section(RA0, "Band-5g", "pass-24g-1", "");
    preview_error("{\"target\":\"all\",\"ssid\":\"Band-5g\"}", "no_change");
    preview("{\"target\":\"all\",\"ssid\":\"Band-24g\"}", plan, health, output, sizeof(output));   /* rax0 still differs */
    reset_both();

    /* 15. Success: preview lists both baselines, apply writes both, one reload of
     *     all radios, hostapd checked on both, SAE only where the band uses it. */
    preview("{\"target\":\"all\",\"ssid\":\"Unified\",\"password\":\"unified pass 1\"}", plan, health, output, sizeof(output));
    CHECK(strstr(output, "\"target\":\"all\",\"targets\":[\"rax0\",\"ra0\"]") != NULL);
    CHECK(strstr(output, "\"ssid\":[{\"target\":\"rax0\",\"before\":\"Band-5g\",\"after\":\"Unified\"},"
                         "{\"target\":\"ra0\",\"before\":\"Band-24g\",\"after\":\"Unified\"}]") != NULL);
    CHECK(strstr(output, "\"password_changed\":true") != NULL);
    CHECK(strstr(output, "unified pass") == NULL);
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Band-24g", "pass-24g-1", "");
    reloads = fake.reloads;
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"status\":\"pending_health_confirmation\",\"target\":\"all\",\"targets\":[\"rax0\",\"ra0\"]") != NULL);
    CHECK(strstr(output, "unified pass") == NULL);
    CHECK(fake.reloads == reloads + 1U && strcmp(fake.radio, "(all)") == 0);
    expect_config(RAX0, "Unified", "unified pass 1", "unified pass 1");
    expect_config(RA0, "Unified", "unified pass 1", "");
    CHECK(strcmp(fake.live[RAX0], "Unified") == 0 && strcmp(fake.live[RA0], "Unified") == 0);
    CHECK(confirm(health, output, sizeof(output)) == 0);
    CHECK(strstr(output, "\"status\":\"confirmed\"") != NULL);

    /* 16. hostapd on only one band keeps the old SSID: both bands rolled back to
     *     their own, different, previous SSIDs. */
    reset_both();
    preview("{\"target\":\"all\",\"ssid\":\"Half-up\"}", plan, health, output, sizeof(output));
    fake.hostapd_stuck = 1U << RA0;
    rollbacks = fake.rollbacks;
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "verify_failed");
    fake.hostapd_stuck = 0U;
    CHECK(fake.rollbacks == rollbacks + 1U);
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Band-24g", "pass-24g-1", "");
    CHECK(strcmp(fake.live[RAX0], "Band-5g") == 0 && strcmp(fake.live[RA0], "Band-24g") == 0);

    /* 17. UCI commit fails on the second band after the first was written:
     *     the first band is restored too. */
    preview("{\"target\":\"all\",\"ssid\":\"Half-written\",\"password\":\"half pass 12\"}", plan, health, output, sizeof(output));
    fake.commit_fails = 1U << RA0;
    reloads = fake.reloads;
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "commit_failed");
    fake.commit_fails = 0U;
    CHECK(fake.reloads == reloads);
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Band-24g", "pass-24g-1", "");

    /* 18. Only one band edited between preview and apply: refused, nothing written. */
    preview("{\"target\":\"all\",\"ssid\":\"Late-all\"}", plan, health, output, sizeof(output));
    write_section(RA0, "Edited-24g", "pass-24g-1", "");
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "baseline_mismatch");
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Edited-24g", "pass-24g-1", "");

    /* 19. No health confirm before the deadline: the guard restores both bands. */
    reset_both();
    preview("{\"target\":\"all\",\"ssid\":\"Timeout-all\",\"password\":\"timeout pass\"}", plan, health, output, sizeof(output));
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    expect_config(RAX0, "Timeout-all", "timeout pass", "timeout pass");
    expect_config(RA0, "Timeout-all", "timeout pass", "");
    expire_pending();
    expect_config(RAX0, "Band-5g", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Band-24g", "pass-24g-1", "");
    CHECK(strcmp(fake.live[RAX0], "Band-5g") == 0 && strcmp(fake.live[RA0], "Band-24g") == 0);
    CHECK(confirm(health, output, sizeof(output)) != 0); expect_error(output, "health_confirmation_failed");

    /* 20. An "all" plan works once; an SSID-only change keeps each band's password. */
    preview("{\"target\":\"all\",\"ssid\":\"Once\"}", plan, health, output, sizeof(output));
    CHECK(apply(plan, "true", output, sizeof(output)) == 0);
    CHECK(confirm(health, output, sizeof(output)) == 0);
    CHECK(apply(plan, "true", output, sizeof(output)) != 0); expect_error(output, "not_found");
    expect_config(RAX0, "Once", "pass-5g-1", "pass-5g-1");
    expect_config(RA0, "Once", "pass-24g-1", "");

    puts("test_wifi_set_host: OK");
    return 0;
}
