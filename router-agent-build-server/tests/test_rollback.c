#define _POSIX_C_SOURCE 200809L

#include "mock_apply.h"
#include "network_plan.h"
#include "rollback.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define TEST_ID "0123456789abcdef0123456789abcdef"

typedef struct {
    char root[256];
    char state[256];
    char config[256];
} fixture_t;

static void fail(const char *message, int line)
{
    (void)fprintf(stderr, "rollback test failure at line %d: %s (errno=%d)\n",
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

static void read_file(const char *path, char *output, size_t size)
{
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t count;
    CHECK(descriptor >= 0);
    count = read(descriptor, output, size - 1U);
    CHECK(count >= 0);
    output[(size_t)count] = '\0';
    CHECK(close(descriptor) == 0);
}

static fixture_t fixture_create(void)
{
    fixture_t fixture;
    char template_path[] = "/tmp/router-agent-rollback-XXXXXX";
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

static void context_open(rb_context_t *context, fixture_t *fixture,
                         rb_mock_apply_t *mock)
{
    CHECK(rb_context_init(context, fixture->state, fixture->config,
                          rb_mock_apply, mock) == 0);
    CHECK(rb_lock(context) == 0);
}

static void make_pending(rb_context_t *context, rb_scope_t scope, int64_t deadline)
{
    CHECK(rb_prepare(context, TEST_ID, scope, deadline) == 0);
    CHECK(rb_transition(context, RB_STATE_COMMITTED) == 0);
    CHECK(rb_transition(context, RB_STATE_APPLYING) == 0);
    CHECK(rb_transition(context, RB_STATE_PENDING_HEALTH_CONFIRMATION) == 0);
}

static void assert_state(rb_context_t *context, rb_state_t expected)
{
    rb_record_t record;
    CHECK(rb_load_current(context, &record) == 0);
    CHECK(record.state == expected);
}

static void assert_finalized(fixture_t *fixture, const char *expected_state)
{
    char path[256];
    char contents[256];
    path_join(path, sizeof(path), fixture->state,
              "transactions/pending/finalized.record");
    read_file(path, contents, sizeof(contents));
    CHECK(strstr(contents, expected_state) != NULL);
}

static void test_state_machine_and_confirmation(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    char finalized[256];
    char backup[256];
    make_pending((context_open(&context, &fixture, &mock), &context), RB_SCOPE_NETWORK, 200);
    errno = 0;
    CHECK(rb_transition(&context, RB_STATE_COMMITTED) != 0);
    CHECK(errno == EINVAL);
    CHECK(rb_confirm(&context) == 0);
    path_join(finalized, sizeof(finalized), fixture.state,
              "transactions/pending/finalized.record");
    path_join(backup, sizeof(backup), fixture.state,
              "transactions/pending/config.backup");
    CHECK(access(finalized, F_OK) == 0);
    CHECK(access(backup, F_OK) != 0);
    errno = 0;
    { rb_record_t record; CHECK(rb_load_current(&context, &record) != 0); }
    CHECK(errno == ENOENT);
    rb_context_close(&context);
}

static void test_serialization_lock(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t first;
    rb_context_t second;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    context_open(&first, &fixture, &mock);
    CHECK(rb_context_init(&second, fixture.state, fixture.config,
                          rb_mock_apply, &mock) == 0);
    errno = 0;
    CHECK(rb_lock(&second) != 0);
    CHECK((errno == EWOULDBLOCK) || (errno == EAGAIN));
    rb_context_close(&second);
    rb_context_close(&first);
}

static void test_timeout_restore(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    char network[256];
    char contents[64];
    struct stat status;
    context_open(&context, &fixture, &mock);
    make_pending(&context, RB_SCOPE_NETWORK, 100);
    path_join(network, sizeof(network), fixture.config, "network");
    write_file(network, "changed\n", 0644);
    CHECK(rb_guard_check(&context, 99, false) == 0);
    CHECK(mock.calls == 0U);
    CHECK(rb_guard_check(&context, 100, false) == 1);
    CHECK(mock.calls == 1U);
    read_file(network, contents, sizeof(contents));
    CHECK(strcmp(contents, "old-network\n") == 0);
    CHECK(stat(network, &status) == 0);
    CHECK((status.st_mode & 0777) == 0644);
    assert_finalized(&fixture, "state=rolled_back\n");
    { rb_record_t record; CHECK(rb_load_current(&context, &record) != 0); }
    rb_context_close(&context);
}

static void test_restart_and_reboot_pending(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t first;
    rb_context_t restarted;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    context_open(&first, &fixture, &mock);
    make_pending(&first, RB_SCOPE_WIRELESS, 1000);
    rb_context_close(&first);
    context_open(&restarted, &fixture, &mock);
    CHECK(rb_guard_check(&restarted, 10, true) == 1);
    CHECK(mock.calls == 1U);
    assert_finalized(&fixture, "state=rolled_back\n");
    rb_context_close(&restarted);

    fixture = fixture_create();
    mock.calls = 0U;
    context_open(&first, &fixture, &mock);
    make_pending(&first, RB_SCOPE_NETWORK, 5000);
    rb_context_close(&first);
    context_open(&restarted, &fixture, &mock);
    CHECK(rb_guard_check(&restarted, 1, true) == 1);
    CHECK(mock.calls == 1U);
    rb_context_close(&restarted);
}

static void test_backup_failures(void)
{
    rb_failpoint_t points[] = {RB_FAIL_WRITE_ENOSPC, RB_FAIL_FILE_FSYNC,
                               RB_FAIL_DIRECTORY_FSYNC};
    size_t index;
    for (index = 0U; index < (sizeof(points) / sizeof(points[0])); index++) {
        fixture_t fixture = fixture_create();
        rb_context_t context;
        rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
        rb_record_t record;
        context_open(&context, &fixture, &mock);
        rb_set_failpoint(&context, points[index]);
        CHECK(rb_prepare(&context, TEST_ID, RB_SCOPE_NETWORK, 100) != 0);
        CHECK(rb_load_current(&context, &record) != 0);
        rb_context_close(&context);
    }
    {
        fixture_t fixture = fixture_create();
        rb_context_t context;
        rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
        context_open(&context, &fixture, &mock);
        rb_set_failpoint(&context, RB_FAIL_SHORT_WRITE);
        CHECK(rb_prepare(&context, TEST_ID, RB_SCOPE_NETWORK, 100) == 0);
        assert_state(&context, RB_STATE_STAGED);
        rb_context_close(&context);
    }
}

static void test_symlink_rejected(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    char network[256];
    path_join(network, sizeof(network), fixture.config, "network");
    CHECK(unlink(network) == 0);
    CHECK(symlink("wireless", network) == 0);
    context_open(&context, &fixture, &mock);
    CHECK(rb_prepare(&context, TEST_ID, RB_SCOPE_NETWORK, 100) != 0);
    rb_context_close(&context);
}

static void test_restore_and_reapply_failures(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    char backup[256];
    context_open(&context, &fixture, &mock);
    make_pending(&context, RB_SCOPE_NETWORK, 100);
    rb_set_failpoint(&context, RB_FAIL_RESTORE_RENAME);
    CHECK(rb_guard_check(&context, 100, false) < 0);
    assert_state(&context, RB_STATE_ROLLBACK_FAILED);
    CHECK(mock.calls == 0U);
    path_join(backup, sizeof(backup), fixture.state,
              "transactions/pending/config.backup");
    CHECK(access(backup, F_OK) == 0);
    rb_context_close(&context);

    fixture = fixture_create();
    mock.calls = 0U;
    mock.result = -1;
    context_open(&context, &fixture, &mock);
    make_pending(&context, RB_SCOPE_WIRELESS, 100);
    CHECK(rb_guard_check(&context, 100, false) < 0);
    CHECK(mock.calls == 1U);
    assert_state(&context, RB_STATE_ROLLBACK_FAILED);
    path_join(backup, sizeof(backup), fixture.state,
              "transactions/pending/config.backup");
    CHECK(access(backup, F_OK) == 0);
    rb_context_close(&context);
}

static void test_network_plan_lifecycle(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_network_request_t request = {"lan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    rb_network_request_t mismatch = {"wan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    rb_network_plan_t plan;
    rb_network_plan_t loaded;
    rb_network_plan_t consumed;
    context_open(&context, &fixture, &mock);
    CHECK(rb_network_plan_create(&context, &request, &plan) == 0);
    CHECK(strlen(plan.token) == RB_NETWORK_PLAN_TOKEN_HEX_LEN);
    CHECK(rb_network_plan_load(&context, plan.token, &loaded) == 0);
    CHECK(rb_network_plan_verify_request(&loaded, &request) == 0);
    CHECK(rb_network_plan_verify_request(&loaded, &mismatch) != 0);
    CHECK(errno == EINVAL);
    CHECK(rb_network_plan_consume(&context, plan.token, &request, &consumed) == 0);
    CHECK(consumed.state == RB_NETWORK_PLAN_STATE_CONSUMED);
    errno = 0;
    CHECK(rb_network_plan_load(&context, plan.token, &loaded) != 0);
    CHECK(errno == EEXIST);
    errno = 0;
    CHECK(rb_network_plan_consume(&context, plan.token, &request, &consumed) != 0);
    CHECK(errno == EEXIST);
    rb_context_close(&context);
}

static void test_network_plan_rejections(void)
{
    fixture_t fixture = fixture_create();
    rb_context_t context;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_network_request_t request = {"lan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    rb_network_plan_t plan;
    char invalid_token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char path[256];
    context_open(&context, &fixture, &mock);
    CHECK(rb_network_plan_create(&context, &request, &plan) == 0);
    (void)memset(invalid_token, '0', sizeof(invalid_token));
    invalid_token[sizeof(invalid_token) - 1U] = '\0';
    errno = 0;
    CHECK(rb_network_plan_load(&context, invalid_token, &plan) != 0);
    CHECK((errno == EINVAL) || (errno == ENOENT));
    errno = 0;
    CHECK(rb_network_plan_load(&context, plan.token, &plan) == 0);
    CHECK(rb_network_plan_verify_request(&plan, &request) == 0);
    path_join(path, sizeof(path), fixture.state, "plans");
    CHECK(access(path, F_OK) == 0);
    rb_context_close(&context);
}

int main(void)
{
    test_state_machine_and_confirmation();
    test_serialization_lock();
    test_timeout_restore();
    test_restart_and_reboot_pending();
    test_backup_failures();
    test_symlink_rejected();
    test_restore_and_reapply_failures();
    test_network_plan_lifecycle();
    test_network_plan_rejections();
    (void)puts("Rollback foundation host tests passed");
    return 0;
}
