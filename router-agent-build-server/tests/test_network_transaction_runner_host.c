#define _POSIX_C_SOURCE 200809L
#include "network_transaction_runner.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    rb_network_request_t current;
    unsigned int commits;
    unsigned int applies;
    int guard_running;
    FILE *output;
} fixture_t;

static void fail(const char *text, int line) { (void)fprintf(stderr, "runner test failure at %d: %s\n", line, text); exit(1); }
#define CHECK(value) do { if (!(value)) fail(#value, __LINE__); } while (0)

static int read_lan(void *private_data, rb_network_request_t *request)
{
    fixture_t *fixture = private_data;
    *request = fixture->current;
    return 0;
}

static int commit_lan(void *private_data, const rb_network_request_t *request)
{
    fixture_t *fixture = private_data;
    fixture->commits++;
    fixture->current = *request;
    return 0;
}

static int apply_network(rb_scope_t scope, void *private_data)
{
    fixture_t *fixture = private_data;
    long position;
    CHECK(scope == RB_SCOPE_NETWORK);
    position = ftell(fixture->output);
    CHECK(position > 0);
    fixture->applies++;
    return 0;
}

static int guard_running(void *private_data)
{
    return ((fixture_t *)private_data)->guard_running;
}

static void write_file(const char *path, const char *contents)
{
    FILE *file = fopen(path, "w");
    CHECK(file != NULL);
    CHECK(fputs(contents, file) >= 0);
    CHECK(fclose(file) == 0);
}

int main(void)
{
    char root[] = "/tmp/router-runner-test-XXXXXX";
    char state[256];
    char config[256];
    char network[256];
    char backup[320];
    char json[512];
    rb_context_t context;
    rb_record_t record;
    rb_network_uci_ops_t ops = { read_lan, commit_lan };
    fixture_t fixture = { { "lan", "static", "192.168.88.1", "255.255.255.0", "192.168.88.254" }, 0U, 0U, 1, NULL };
    long size;
    time_t before = time(NULL);

    CHECK(mkdtemp(root) != NULL);
    CHECK(snprintf(state, sizeof(state), "%s/state", root) > 0);
    CHECK(snprintf(config, sizeof(config), "%s/config", root) > 0);
    CHECK(mkdir(state, 0700) == 0);
    CHECK(mkdir(config, 0700) == 0);
    CHECK(snprintf(network, sizeof(network), "%s/network", config) > 0);
    write_file(network, "config interface 'lan'\n\toption proto 'static'\n\toption ipaddr '192.168.88.1'\n");
    fixture.output = tmpfile();
    CHECK(fixture.output != NULL);
    CHECK(rb_context_init(&context, state, config, apply_network, &fixture) == 0);
    fixture.guard_running = 0;
    CHECK(router_network_transaction_run(&context, &ops, &fixture,
                                         guard_running, &fixture, fixture.output) != 0);
    CHECK(errno == ESRCH && fixture.commits == 0U && fixture.applies == 0U);
    fixture.guard_running = 1;
    (void)snprintf(fixture.current.ipaddr, sizeof(fixture.current.ipaddr), "%s", "192.168.77.1");
    CHECK(router_network_transaction_run(&context, &ops, &fixture,
                                         guard_running, &fixture, fixture.output) != 0);
    CHECK(errno == ESTALE && fixture.commits == 0U && fixture.applies == 0U);
    (void)snprintf(fixture.current.ipaddr, sizeof(fixture.current.ipaddr), "%s", "192.168.88.1");
    CHECK(router_network_transaction_run(&context, &ops, &fixture,
                                         guard_running, &fixture, fixture.output) == 0);
    CHECK(fixture.commits == 1U && fixture.applies == 1U);
    CHECK(strcmp(fixture.current.ipaddr, "192.168.10.1") == 0);
    CHECK(strcmp(fixture.current.proto, "static") == 0);
    CHECK(strcmp(fixture.current.netmask, "255.255.255.0") == 0);
    CHECK(strcmp(fixture.current.gateway, "192.168.88.254") == 0);
    CHECK(rb_load_current(&context, &record) == 0);
    CHECK(record.state == RB_STATE_PENDING_HEALTH_CONFIRMATION);
    CHECK(record.deadline >= (int64_t)before + 60 && record.deadline <= (int64_t)time(NULL) + 60);
    CHECK(snprintf(backup, sizeof(backup), "%s/transactions/pending/config.backup", state) > 0);
    CHECK(access(backup, F_OK) == 0);
    CHECK(fseek(fixture.output, 0L, SEEK_END) == 0);
    size = ftell(fixture.output);
    CHECK(size > 0 && (size_t)size < sizeof(json));
    CHECK(fseek(fixture.output, 0L, SEEK_SET) == 0);
    CHECK(fread(json, 1U, (size_t)size, fixture.output) == (size_t)size);
    json[size] = '\0';
    CHECK(strstr(json, "\"plan_token\":") != NULL);
    CHECK(strstr(json, "\"deadline\":") != NULL);
    CHECK(strstr(json, "\"expected_new_ip\":\"192.168.10.1\"") != NULL);
    rb_context_close(&context);
    CHECK(fclose(fixture.output) == 0);

    puts("network transaction runner host test passed");
    return 0;
}
