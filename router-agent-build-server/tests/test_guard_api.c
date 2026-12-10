#define _POSIX_C_SOURCE 200809L

#include "../src/tools/rollback/rollback.h"
#include "../src/tools/rollback/network_plan.h"
#include "../src/tools/rollback/mock_apply.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define TEST_ID "0123456789abcdef0123456789abcdef"

static void fail(const char *message, int line)
{
    (void)fprintf(stderr, "guard test failure at line %d: %s (errno=%d)\n",
                  line, message, errno);
    exit(1);
}

#define CHECK(expression) do { if (!(expression)) fail(#expression, __LINE__); } while (0)

static void path_join(char *output, size_t size, const char *left, const char *right)
{
    int count = snprintf(output, size, "%s/%s", left, right);
    CHECK((count > 0) && ((size_t)count < size));
}

static void write_file(const char *path, const char *contents, mode_t mode)
{
    int descriptor = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    size_t size = strlen(contents);
    CHECK(descriptor >= 0);
    CHECK(write(descriptor, contents, size) == (ssize_t)size);
    CHECK(close(descriptor) == 0);
}

/* read_file helper removed - unused in this test */

typedef struct {
    char root[256];
    char state[256];
    char config[256];
} fixture_t;

static fixture_t fixture_create(void)
{
    fixture_t fixture;
    char template_path[] = "/tmp/router-agent-guard-XXXXXX";
    char network[256];
    char wireless[256];
    char *created = mkdtemp(template_path);
    CHECK(created != NULL);
    (void)memset(&fixture, 0, sizeof(fixture));
    (void)snprintf(fixture.root, sizeof(fixture.root), "%s", created);
    path_join(fixture.state, sizeof(fixture.state), fixture.root, "state");
    path_join(fixture.config, sizeof(fixture.config), fixture.root, "config");
    CHECK(mkdir(fixture.state, 0700) == 0);
    CHECK(mkdir(fixture.config, 0700) == 0);
    path_join(network, sizeof(network), fixture.config, "network");
    path_join(wireless, sizeof(wireless), fixture.config, "wireless");
    write_file(network, "old-network\n", 0644);
    write_file(wireless, "old-wireless\n", 0600);
    return fixture;
}

static void context_open(rb_context_t *context, fixture_t *fixture, rb_mock_apply_t *mock)
{
    CHECK(rb_context_init(context, fixture->state, fixture->config, rb_mock_apply, mock) == 0);
    CHECK(rb_lock(context) == 0);
}

static void test_guard_arm_finalize_and_rollback(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_network_request_t request = {"lan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    rb_network_plan_t plan;
    char pending_path[256];

    context_open(&context, &fixture, &mock);
    CHECK(rb_network_plan_create(&context, &request, &plan) == 0);
    CHECK(strlen(plan.token) == RB_NETWORK_PLAN_TOKEN_HEX_LEN);

    errno = 0;
    CHECK(rb_guard_arm(&context, plan.token, &request) == 0);

    /* status must be readable immediately after arm and contain the plan token */
    {
        rb_record_t status;
        CHECK(rb_guard_status(&context, plan.token, &status) == 0);
        CHECK(strcmp(status.plan_token, plan.token) == 0);
        CHECK(status.state == RB_STATE_STAGED);
    }

    path_join(pending_path, sizeof(pending_path), fixture.state, "transactions/pending/config.backup");
    CHECK(access(pending_path, F_OK) == 0);

    CHECK(rb_transition(&context, RB_STATE_COMMITTED) == 0);
    CHECK(rb_transition(&context, RB_STATE_APPLYING) == 0);
    CHECK(rb_transition(&context, RB_STATE_PENDING_HEALTH_CONFIRMATION) == 0);
    /* Only pending-health state can finalize and prevent rollback. */
    CHECK(rb_guard_finalize(&context, plan.token) == 0);
    CHECK(access(pending_path, F_OK) != 0);

    rb_context_close(&context);
}

static void test_guard_rejects_bad_token_and_double_arm(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_network_request_t request = {"lan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    rb_network_plan_t plan;

    context_open(&context, &fixture, &mock);
    CHECK(rb_network_plan_create(&context, &request, &plan) == 0);

    /* wrong token */
    errno = 0;
    CHECK(rb_guard_arm(&context, "deadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeef", &request) != 0);

    /* arm succeeds once */
    CHECK(rb_guard_arm(&context, plan.token, &request) == 0);
    errno = 0;
    /* arm again should be rejected due to existing pending */
    CHECK(rb_guard_arm(&context, plan.token, &request) != 0);

    rb_context_close(&context);
}

static void test_guard_deadline_and_recover(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_network_request_t request = {"lan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    rb_network_plan_t plan;

    context_open(&context, &fixture, &mock);
    CHECK(rb_network_plan_create(&context, &request, &plan) == 0);
    CHECK(rb_guard_arm(&context, plan.token, &request) == 0);

    /* Trigger guard check at deadline to cause rollback */
    CHECK(rb_guard_check(&context, plan.deadline, false) == 1);
    CHECK(mock.calls == 1U);

    rb_context_close(&context);
}

int main(void)
{
    test_guard_arm_finalize_and_rollback();
    test_guard_rejects_bad_token_and_double_arm();
    test_guard_deadline_and_recover();
    (void)puts("Guard API host tests passed");
    return 0;
}
