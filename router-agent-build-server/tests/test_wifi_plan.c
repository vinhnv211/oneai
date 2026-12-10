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
    FILE *file;

    CHECK(mkdtemp(root) != NULL);
    CHECK(rb_context_init(&context, root, root, rb_mock_apply, &mock) == 0);

    /* Request validation. */
    request = make_request("Oneai-new", "new pass 123");
    CHECK(rb_wifi_request_valid(&request));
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
    CHECK(rb_wifi_plan_create(&context, &request, "Oneai-test", 1000, &plan) == 0);
    CHECK(rb_network_plan_token_valid(plan.token) && rb_network_plan_token_valid(plan.health_token));
    CHECK(strcmp(plan.token, plan.health_token) != 0);
    CHECK(plan.expires == 1000 + RB_WIFI_PLAN_TTL_SECONDS);
    (void)snprintf(path, sizeof(path), "%s/plans/%s", root, plan.token);
    CHECK(stat(path, &status) == 0 && (status.st_mode & 0777) == 0600);
    CHECK(rb_wifi_plan_create(&context, &request, "bad\nssid", 1000, &taken) != 0 && errno == EINVAL);

    /* Take: same content back, file gone, second take fails. */
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) == 0);
    CHECK(strcmp(taken.token, plan.token) == 0 && strcmp(taken.health_token, plan.health_token) == 0);
    CHECK(strcmp(taken.request.target, "rax0") == 0);
    CHECK(taken.request.set_ssid && strcmp(taken.request.ssid, "Oneai-new") == 0);
    CHECK(taken.request.set_password && strcmp(taken.request.password, "new pass 123") == 0);
    CHECK(strcmp(taken.baseline_ssid, "Oneai-test") == 0 && taken.expires == plan.expires);
    CHECK(stat(path, &status) != 0 && errno == ENOENT);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) != 0 && errno == ENOENT);

    /* SSID-only plan has no password line at all. */
    request = make_request("Only-ssid", NULL);
    CHECK(rb_wifi_plan_create(&context, &request, "Oneai-test", 1000, &plan) == 0);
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
    CHECK(rb_wifi_plan_create(&context, &request, "Oneai-test", 1000, &plan) == 0);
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
                   "kind=wifi\ntarget=rax0\nssid=a$(reboot)\nbaseline_ssid=x\nhealth_token=%s\nexpires=9999\n",
                   plan.health_token);
    CHECK(rb_plan_write(&context, plan.token, text, strlen(text)) == 0);
    CHECK(rb_wifi_plan_take(&context, plan.token, 1001, &taken) != 0 && errno == EINVAL);

    rb_context_close(&context);
    puts("test_wifi_plan: OK");
    return 0;
}

