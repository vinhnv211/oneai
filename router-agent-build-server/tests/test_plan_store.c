#define _POSIX_C_SOURCE 200809L
#include "network_plan.h"
#include "mock_apply.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(void)
{
    char root[] = "/tmp/plan-store-XXXXXX";
    char token[RB_NETWORK_PLAN_TOKEN_HEX_LEN + 1U];
    char buffer[128];
    char path[256];
    struct stat status;
    rb_mock_apply_t mock = {0U, RB_SCOPE_NETWORK, 0};
    rb_context_t context;
    CHECK(mkdtemp(root) != NULL);
    CHECK(rb_context_init(&context, root, root, rb_mock_apply, &mock) == 0);
    CHECK(rb_plan_new_token(token, sizeof(token)) == 0);
    CHECK(rb_network_plan_token_valid(token));
    CHECK(rb_plan_new_token(token, 10U) != 0);
    CHECK(rb_plan_write(&context, token, "a=1\n", 4U) == 0);
    (void)snprintf(path, sizeof(path), "%s/plans/%s", root, token);
    CHECK(stat(path, &status) == 0);
    CHECK((status.st_mode & 0777) == 0600);
    CHECK(rb_plan_read(&context, token, buffer, sizeof(buffer)) == 0);
    CHECK(strcmp(buffer, "a=1\n") == 0);
    CHECK(rb_plan_write(&context, "../evil", "x", 1U) != 0);
    CHECK(rb_plan_read(&context, "../evil", buffer, sizeof(buffer)) != 0);
    CHECK(rb_plan_remove(&context, token) == 0);
    CHECK(rb_plan_read(&context, token, buffer, sizeof(buffer)) != 0 && errno == ENOENT);
    rb_context_close(&context);
    puts("test_plan_store: OK");
    return 0;
}

