#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native_apply.h"

typedef struct {
    int connect_failure;
    int lookup_result;
    int invoke_result;
    unsigned int disconnects;
    char object[64];
    char method[32];
    uint32_t object_id;
    int timeout_ms;
} fake_t;

static void fail(const char *message, int line) { (void)fprintf(stderr, "native apply test failure at %d: %s\n", line, message); exit(1); }
#define CHECK(x) do { if (!(x)) fail(#x, __LINE__); } while (0)

static void *fake_connect(void *private_data)
{
    fake_t *fake = (fake_t *)private_data;
    return fake->connect_failure != 0 ? NULL : fake;
}
static int fake_lookup(void *context, const char *object, uint32_t *object_id)
{
    fake_t *fake = (fake_t *)context;
    (void)snprintf(fake->object, sizeof(fake->object), "%s", object);
    *object_id = 42U;
    return fake->lookup_result;
}
static int fake_invoke(void *context, uint32_t object_id, const char *method, int timeout_ms)
{
    fake_t *fake = (fake_t *)context;
    fake->object_id = object_id;
    fake->timeout_ms = timeout_ms;
    (void)snprintf(fake->method, sizeof(fake->method), "%s", method);
    return fake->invoke_result;
}
static void fake_disconnect(void *context) { ((fake_t *)context)->disconnects += 1U; }

static const rb_native_apply_ops_t ops = { fake_connect, fake_lookup, fake_invoke, fake_disconnect };

static void mapping_case(rb_scope_t scope, const char *object, const char *method)
{
    fake_t fake = {0};
    CHECK(rb_native_apply_with_ops(scope, &ops, &fake) == 0);
    CHECK(strcmp(fake.object, object) == 0); CHECK(strcmp(fake.method, method) == 0);
    CHECK(fake.object_id == 42U); CHECK(fake.timeout_ms == RB_NATIVE_APPLY_TIMEOUT_MS);
    CHECK(fake.timeout_ms > 0); CHECK(fake.disconnects == 1U);
}

int main(void)
{
    fake_t fake = {0};
    mapping_case(RB_SCOPE_NETWORK, "network", "reload");
    fake = (fake_t){0}; CHECK(rb_native_apply_with_ops(RB_SCOPE_WIRELESS, &ops, &fake) != 0); CHECK(fake.object[0] == '\0');
    fake.connect_failure = 1; CHECK(rb_native_apply_with_ops(RB_SCOPE_NETWORK, &ops, &fake) != 0);
    fake = (fake_t){0}; fake.lookup_result = -1; CHECK(rb_native_apply_with_ops(RB_SCOPE_NETWORK, &ops, &fake) != 0); CHECK(fake.disconnects == 1U); CHECK(fake.method[0] == '\0');
    fake = (fake_t){0}; fake.invoke_result = -1; CHECK(rb_native_apply_with_ops(RB_SCOPE_NETWORK, &ops, &fake) != 0); CHECK(fake.disconnects == 1U);
    fake = (fake_t){0}; fake.invoke_result = -2; CHECK(rb_native_apply_with_ops(RB_SCOPE_NETWORK, &ops, &fake) != 0); CHECK(fake.timeout_ms == RB_NATIVE_APPLY_TIMEOUT_MS);
    fake = (fake_t){0}; CHECK(rb_native_apply_with_ops((rb_scope_t)99, &ops, &fake) != 0); CHECK(fake.object[0] == '\0');
    puts("Native apply host tests passed");
    return 0;
}
