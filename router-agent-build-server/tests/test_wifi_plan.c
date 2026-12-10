#define _POSIX_C_SOURCE 200809L
#include "wifi_plan.h"
#include "mock_apply.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static rb_wifi_request_t make_request(const char *ssid, const char *password)
{
    rb_wifi_request_t request;
    (void)memset(&request, 0, sizeof(request));
    (void)snprintf(request.target, sizeof(request.target), "rax0");
    if (ssid != NULL) { request.set_ssid = true; (void)snprintf(request.ssid, sizeof(request.ssid), "%s", ssid); }
    if (password != NULL) { request.set_password = true; (void)snprintf(request.password, sizeof(request.password), "%s", password); }
    return request;
}

static int create(rb_context_t *context, const rb_wifi_request_t *request, const char *baseline,
                  int64_t now, rb_wifi_plan_t *plan)
{
    rb_wifi_ssid_t one[1];
    (void)snprintf(one[0], sizeof(one[0]), "%s", baseline);
    return rb_wifi_plan_create(context, request, one, 1U, now, plan);
}

int main(void)
{
    char root[] = "/tmp/wifi-plan-XXXXXX";
    char path[256];
    char text[512];
    struct stat status;
    rb_mock_apply_t mock = {0U, RB_SCOPE_WIRELESS, 0};
    rb_context_t context;
    rb_wifi_request_t request;
    rb_wifi_plan_t plan;
    rb_wifi_plan_t taken;
    rb_wifi_plan_t zero;
    rb_wifi_ssid_t both[2];
    FILE *file;

    CHECK(mkdtemp(root) != NULL);
    CHECK(rb_context_init(&context, root, root, rb_mock_apply, &mock) == 0);

    /* Request validation. */
    request = make_request("Oneai-new", "new pass 123");
    CHECK(rb_wifi_request_valid(&request));
    (void)snprintf(request.target, sizeof(request.target), "all");
    CHECK(rb_wifi_request_valid(&request));
    (void)snprintf(request.target, sizeof(request.target), "All");
    CHECK(!rb_wifi_request_valid(&request));
    request = make_request("Oneai-new", NULL);
    CHECK(rb_wifi_request_valid(&request));
    request = make_request(NULL, "new pass 123");
    CHECK(rb_wifi_request_valid(&request));
    request = make_request(NULL, NULL);
    CHECK(!rb_wifi_request_valid(&request));
    request = make_request("a$(reboot)", NULL);
    CHECK(!rb_wifi_request_valid(&request));
    request = make_request(NULL, "short");
    CHECK(!rb_wifi_request_valid(&request));
    request = make_request("x", NULL);
    (void)snprintf(request.target, sizeof(request.target), "ra2");
    CHECK(!rb_wifi_request_valid(&request));

    /* Create: 0600 file, two different tokens, expiry = now + TTL. */
    request = make_request("Oneai-new", "new pass 123");
    CHECK(create(&context, &request, "Oneai-test", 1000, &plan) == 0);
    CHECK(rb_network_plan_token_valid(plan.token) && rb_network_plan_token_valid(plan.health_token));
    CHECK(strcmp(plan.token, plan.health_token) != 0);
    CHECK(plan.expires == 1000 + RB_WIFI_PLAN_TTL_SECONDS);
    (void)snprintf(path, sizeof(path), "%s/plans/%s", root, plan.token);
    CHECK(stat(path, &status) == 0 && (status.st_mode & 0777) == 0600);
    CHECK(create(&context, &request, "bad\nssid", 1000, &taken) != 0 && errno == EINVAL);

    /* Take: same content back, file gone, second take fails. */
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) == 0);
    CHECK(strcmp(taken.token, plan.token) == 0 && strcmp(taken.health_token, plan.health_token) == 0);
    CHECK(strcmp(taken.request.target, "rax0") == 0);
    CHECK(taken.request.set_ssid && strcmp(taken.request.ssid, "Oneai-new") == 0);
    CHECK(taken.request.set_password && strcmp(taken.request.password, "new pass 123") == 0);
    CHECK(taken.target_count == 1U && strcmp(taken.baseline_ssid[0], "Oneai-test") == 0);
    CHECK(taken.expires == plan.expires);
    CHECK(stat(path, &status) != 0 && errno == ENOENT);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) != 0 && errno == ENOENT);

    /* SSID-only plan has no password line at all. */
    request = make_request("Only-ssid", NULL);
    CHECK(create(&context, &request, "Oneai-test", 1000, &plan) == 0);
    (void)snprintf(path, sizeof(path), "%s/plans/%s", root, plan.token);
    file = fopen(path, "r");
    CHECK(file != NULL);
    text[fread(text, 1U, sizeof(text) - 1U, file)] = '\0';
    (void)fclose(file);
    CHECK(strstr(text, "password=") == NULL);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) == 0);
    CHECK(taken.request.set_ssid && !taken.request.set_password);

    /* Expired plan: refused and deleted. */
    request = make_request(NULL, "new pass 123");
    CHECK(create(&context, &request, "Oneai-test", 1000, &plan) == 0);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1000 + RB_WIFI_PLAN_TTL_SECONDS, &taken) != 0 && errno == ETIMEDOUT);
    (void)memset(&zero, 0, sizeof(zero));
    CHECK(memcmp(&taken, &zero, sizeof(zero)) == 0);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) != 0 && errno == ENOENT);

    /* A LAN-style plan file is not a Wi-Fi plan: refused and left in place. */
    CHECK(rb_plan_new_token(plan.token, sizeof(plan.token)) == 0);
    CHECK(rb_plan_write(&context, plan.token, "version=1\nscope=network\n", 24U) == 0);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) != 0 && errno == EINVAL);
    CHECK(rb_plan_read(&context, plan.token, text, sizeof(text)) == 0);

    /* A tampered value is rejected. */
    CHECK(rb_plan_new_token(plan.token, sizeof(plan.token)) == 0);
    (void)snprintf(text, sizeof(text),
                   "kind=wifi\ntarget=rax0\nssid=a$(reboot)\nbaseline_ssid.rax0=x\nhealth_token=%s\nexpires=9999\n",
                   plan.health_token);
    CHECK(rb_plan_write(&context, plan.token, text, strlen(text)) == 0);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) != 0 && errno == EINVAL);

    /* "all": one baseline per band, in table order, round-trips. */
    request = make_request("Unified", "unified pass");
    (void)snprintf(request.target, sizeof(request.target), "all");
    CHECK(rb_wifi_request_valid(&request));
    (void)snprintf(both[0], sizeof(both[0]), "Band-5g");
    (void)snprintf(both[1], sizeof(both[1]), "Band=24g");          /* '=' inside a value is kept */
    CHECK(rb_wifi_plan_create(&context, &request, both, 1U, 1000, &plan) != 0 && errno == EINVAL);
    CHECK(rb_wifi_plan_create(&context, &request, both, 2U, 1000, &plan) == 0);
    CHECK(plan.target_count == 2U);
    (void)snprintf(path, sizeof(path), "%s/plans/%s", root, plan.token);
    file = fopen(path, "r");
    CHECK(file != NULL);
    text[fread(text, 1U, sizeof(text) - 1U, file)] = '\0';
    (void)fclose(file);
    CHECK(strstr(text, "target=all\n") != NULL);
    CHECK(strstr(text, "baseline_ssid.rax0=Band-5g\nbaseline_ssid.ra0=Band=24g\n") != NULL);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) == 0);
    CHECK(strcmp(taken.request.target, "all") == 0 && taken.target_count == 2U);
    CHECK(strcmp(taken.baseline_ssid[0], "Band-5g") == 0 && strcmp(taken.baseline_ssid[1], "Band=24g") == 0);
    CHECK(strcmp(taken.request.password, "unified pass") == 0);

    /* Single target with two baselines is refused at create. */
    request = make_request("x1", NULL);
    CHECK(rb_wifi_plan_create(&context, &request, both, 2U, 1000, &plan) != 0 && errno == EINVAL);

    /* Tampered "all" plans: a missing band, bands out of order, a foreign section,
     * the old single-baseline format. All refused. */
    {
        static const char *const bad_baselines[] = {
            "baseline_ssid.rax0=a\n",
            "baseline_ssid.ra0=b\nbaseline_ssid.rax0=a\n",
            "baseline_ssid.rax0=a\nbaseline_ssid.ra2=b\n",
            "baseline_ssid.rax0=a\nbaseline_ssid.ra0=b\nbaseline_ssid.ra0=c\n",
            "baseline_ssid=a\n"
        };
        size_t index;
        for (index = 0U; index < (sizeof(bad_baselines) / sizeof(bad_baselines[0])); index++) {
            CHECK(rb_plan_new_token(plan.token, sizeof(plan.token)) == 0);
            (void)snprintf(text, sizeof(text), "kind=wifi\ntarget=all\nssid=ok\n%shealth_token=%s\nexpires=9999\n",
                           bad_baselines[index], taken.health_token);
            CHECK(rb_plan_write(&context, plan.token, text, strlen(text)) == 0);
            CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &zero) != 0 && errno == EINVAL);
        }
    }

    rb_context_close(&context);
    puts("test_wifi_plan: OK");
    return 0;
}

