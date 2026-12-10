#define _POSIX_C_SOURCE 200809L
#include "rollback.h"
#include "network_plan.h"
#include "mock_apply.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int write_text(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    if (file == NULL) return -1;
    if (fputs(text, file) < 0) { (void)fclose(file); return -1; }
    return fclose(file);
}

static int read_text(const char *path, char *buffer, size_t size)
{
    FILE *file = fopen(path, "r");
    size_t count;
    if (file == NULL) return -1;
    count = fread(buffer, 1U, size - 1U, file);
    buffer[count] = '\0';
    return fclose(file);
}

int main(void)
{
    char root[] = "/tmp/guard-begin-XXXXXX";
    char config_root[256];
    char wireless[300];
    char plan_token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char health_token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char buffer[128];
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_context_t context;
    rb_record_t record;

    CHECK(mkdtemp(root) != NULL);
    (void)snprintf(config_root, sizeof(config_root), "%s/config", root);
    CHECK(mkdir(config_root, 0700) == 0);
    (void)snprintf(wireless, sizeof(wireless), "%s/wireless", config_root);
    CHECK(write_text(wireless, "ssid=old\n") == 0);
    CHECK(rb_context_init(&context, root, config_root, rb_mock_apply, &mock) == 0);
    CHECK(rb_plan_new_token(plan_token, sizeof(plan_token)) == 0);
    CHECK(rb_plan_new_token(health_token, sizeof(health_token)) == 0);

    /* Invalid tokens are rejected before anything is written. */
    CHECK(rb_guard_begin(&context, RB_SCOPE_WIRELESS, "bad", health_token, 1000) != 0 && errno == EINVAL);
    CHECK(rb_load_current(&context, &record) != 0 && errno == ENOENT);

    /* Begin: record is STAGED with scope, deadline and both tokens. */
    CHECK(rb_guard_begin(&context, RB_SCOPE_WIRELESS, plan_token, health_token, 1000) == 0);
    CHECK(rb_load_current(&context, &record) == 0);
    CHECK(record.scope == RB_SCOPE_WIRELESS);
    CHECK(record.state == RB_STATE_STAGED);
    CHECK(record.deadline == 1000);
    CHECK(strcmp(record.plan_token, plan_token) == 0);
    CHECK(strcmp(record.health_token, health_token) == 0);

    /* Only one transaction at a time. */
    CHECK(rb_guard_begin(&context, RB_SCOPE_WIRELESS, plan_token, health_token, 1000) != 0 && errno == EBUSY);

    /* Simulate apply, then let the deadline pass: wireless config is restored. */
    CHECK(write_text(wireless, "ssid=new\n") == 0);
    CHECK(rb_transition(&context, RB_STATE_COMMITTED) == 0);
    CHECK(rb_transition(&context, RB_STATE_APPLYING) == 0);
    CHECK(rb_transition(&context, RB_STATE_PENDING_HEALTH_CONFIRMATION) == 0);
    CHECK(rb_guard_check(&context, 999, false) == 0);
    CHECK(mock.calls == 0U);
    CHECK(rb_guard_check(&context, 1000, false) == 1);
    CHECK(read_text(wireless, buffer, sizeof(buffer)) == 0);
    CHECK(strcmp(buffer, "ssid=old\n") == 0);
    CHECK(mock.calls == 1U);
    CHECK(mock.last_scope == RB_SCOPE_WIRELESS);
    CHECK(rb_load_current(&context, &record) != 0 && errno == ENOENT);

    rb_context_close(&context);
    puts("test_guard_begin: OK");
    return 0;
}

