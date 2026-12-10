#define _POSIX_C_SOURCE 200809L
#include "wifi_backend.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int set_mode(const char *mode)
{
    char path[512];
    FILE *file;
    (void)snprintf(path, sizeof(path), "%s.mode", RB_WIFI_BIN);
    file = fopen(path, "w");
    if (file == NULL) return -1;
    (void)fputs(mode, file);
    return fclose(file);
}

static int read_side_file(const char *suffix, char *buffer, size_t size)
{
    char path[512];
    FILE *file;
    size_t count;
    (void)snprintf(path, sizeof(path), "%s.%s", RB_WIFI_BIN, suffix);
    file = fopen(path, "r");
    if (file == NULL) return -1;
    count = fread(buffer, 1U, size - 1U, file);
    buffer[count] = '\0';
    return fclose(file);
}

int main(void)
{
    const rb_wifi_target_t *target;
    char buffer[4096];
    time_t started;
    int leak;

    /* Fixed target table: only rax0 and ra0, with their device and vendor radio. */
    target = rb_wifi_target_find("rax0");
    CHECK(target != NULL);
    CHECK(strcmp(target->device, "MT7993_1_1") == 0 && strcmp(target->radio, "MT7993.1.1") == 0);
    target = rb_wifi_target_find("ra0");
    CHECK(target != NULL);
    CHECK(strcmp(target->device, "MT7993_1_2") == 0 && strcmp(target->radio, "MT7993.1.2") == 0);
    CHECK(rb_wifi_target_find("ra2") == NULL);
    CHECK(rb_wifi_target_find("apclix0") == NULL);
    CHECK(rb_wifi_target_find("rax0;reboot") == NULL);
    CHECK(rb_wifi_target_find(NULL) == NULL);
    CHECK(rb_wifi_target_find("all") == NULL);           /* "all" is never a section */

    /* "all" expands to the whole table in order; one name to itself; others to nothing. */
    {
        const rb_wifi_target_t *list[RB_WIFI_TARGETS_MAX];
        CHECK(rb_wifi_targets_expand("all", list, RB_WIFI_TARGETS_MAX) == 2U);
        CHECK(strcmp(list[0]->section, "rax0") == 0 && strcmp(list[1]->section, "ra0") == 0);
        CHECK(rb_wifi_targets_expand("all", list, 1U) == 0U);
        CHECK(rb_wifi_targets_expand("ra0", list, RB_WIFI_TARGETS_MAX) == 1U && list[0] == rb_wifi_target_find("ra0"));
        CHECK(rb_wifi_targets_expand("ra2", list, RB_WIFI_TARGETS_MAX) == 0U);
        CHECK(rb_wifi_targets_expand("ALL", list, RB_WIFI_TARGETS_MAX) == 0U);
        CHECK(rb_wifi_targets_expand(NULL, list, RB_WIFI_TARGETS_MAX) == 0U);
        CHECK(rb_wifi_targets_expand("rax0", NULL, RB_WIFI_TARGETS_MAX) == 0U);
    }

    /* Anything that is not a known radio never reaches execve. */
    CHECK(rb_wifi_reload("MT7993.1.1; reboot", 5U) != 0 && errno == EINVAL);
    CHECK(rb_wifi_reload("MT7993.1.1", 0U) != 0 && errno == EINVAL);

    /* Success: fixed argv, minimal environment, stdout on /dev/null, no fd leak. */
    leak = open("/dev/null", O_RDONLY);
    CHECK(leak >= 0 && dup2(leak, 9) == 9);
    CHECK(set_mode("ok") == 0);
    CHECK(rb_wifi_reload("MT7993.1.1", 5U) == 0);
    CHECK(read_side_file("args", buffer, sizeof(buffer)) == 0);
    CHECK(strcmp(buffer, "reload\nMT7993.1.1\n") == 0);
    CHECK(read_side_file("env", buffer, sizeof(buffer)) == 0);
    CHECK(strstr(buffer, "PATH=/usr/sbin:/usr/bin:/sbin:/bin") != NULL);
    CHECK(strstr(buffer, "HOME=") == NULL);
    CHECK(read_side_file("stdout", buffer, sizeof(buffer)) == 0);
    CHECK(strcmp(buffer, "/dev/null\n") == 0);
    CHECK(read_side_file("fdleak", buffer, sizeof(buffer)) != 0);

    /* No radio: reload everything (used by rollback). */
    CHECK(rb_wifi_reload(NULL, 5U) == 0);
    CHECK(read_side_file("args", buffer, sizeof(buffer)) == 0);
    CHECK(strcmp(buffer, "reload\n") == 0);

    /* Non-zero exit is reported as failure. */
    CHECK(set_mode("fail") == 0);
    CHECK(rb_wifi_reload("MT7993.1.2", 5U) != 0 && errno == EIO);

    /* A hung reload is killed after the timeout. */
    CHECK(set_mode("sleep") == 0);
    started = time(NULL);
    CHECK(rb_wifi_reload("MT7993.1.1", 1U) != 0 && errno == ETIMEDOUT);
    CHECK((time(NULL) - started) <= 3);

    (void)close(9);
    (void)close(leak);
    puts("test_wifi_reload: OK");
    return 0;
}

