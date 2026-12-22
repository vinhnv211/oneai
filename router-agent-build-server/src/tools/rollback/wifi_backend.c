#define _POSIX_C_SOURCE 200809L
#include "wifi_backend.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/wireless.h> /* SIOCGIWESSID; do not mix with <net/if.h> */

#ifndef RB_WIFI_BIN
#define RB_WIFI_BIN "/sbin/wifi"
#endif
#ifndef RB_HOSTAPD_CTRL_DIR
#define RB_HOSTAPD_CTRL_DIR "/var/run/hostapd"
#endif
#ifndef RB_WIFI_CLIENT_DIR
#define RB_WIFI_CLIENT_DIR "/tmp"
#endif
#define RB_HOSTAPD_REPLY_SECONDS 2

static const rb_wifi_target_t targets[] = {
    { "rax0", "MT7993_1_1", "MT7993.1.1" },
    { "ra0",  "MT7993_1_2", "MT7993.1.2" }
};
_Static_assert((sizeof(targets) / sizeof(targets[0])) == RB_WIFI_TARGETS_MAX,
               "RB_WIFI_TARGETS_MAX must match the target table");

const rb_wifi_target_t *rb_wifi_target_find(const char *section)
{
    size_t index;
    if (section == NULL) return NULL;
    for (index = 0U; index < (sizeof(targets) / sizeof(targets[0])); index++) {
        if (strcmp(targets[index].section, section) == 0) return &targets[index];
    }
    return NULL;
}

size_t rb_wifi_targets_expand(const char *name, const rb_wifi_target_t **out, size_t out_count)
{
    const size_t table_count = sizeof(targets) / sizeof(targets[0]);
    const rb_wifi_target_t *single;
    size_t index;
    if ((name == NULL) || (out == NULL)) return 0U;
    if (strcmp(name, RB_WIFI_TARGET_ALL) == 0) {
        if (out_count < table_count) return 0U;
        for (index = 0U; index < table_count; index++) out[index] = &targets[index];
        return table_count;
    }
    single = rb_wifi_target_find(name);
    if ((single == NULL) || (out_count < 1U)) return 0U;
    out[0] = single;
    return 1U;
}

static bool known_radio(const char *radio)
{
    size_t index;
    for (index = 0U; index < (sizeof(targets) / sizeof(targets[0])); index++) {
        if (strcmp(targets[index].radio, radio) == 0) return true;
    }
    return false;
}

static void run_child(char *const argv[])
{
    static char path_variable[] = "PATH=/usr/sbin:/usr/bin:/sbin:/bin";
    char *const environment[] = { path_variable, NULL };
    long limit = sysconf(_SC_OPEN_MAX);
    int null_fd;
    int descriptor;

    (void)setpgid(0, 0);
    null_fd = open("/dev/null", O_RDWR);
    if ((null_fd < 0) || (dup2(null_fd, STDIN_FILENO) < 0) ||
        (dup2(null_fd, STDOUT_FILENO) < 0) || (dup2(null_fd, STDERR_FILENO) < 0)) _exit(126);
    if ((limit < 0) || (limit > 4096)) limit = 4096;
    for (descriptor = 3; descriptor < (int)limit; descriptor++) (void)close(descriptor);
    (void)execve(RB_WIFI_BIN, argv, environment);
    _exit(127);
}

int rb_wifi_reload(const char *radio, unsigned int timeout_seconds)
{
    char name[] = "wifi";
    char verb[] = "reload";
    char radio_copy[16];
    char *argv[4] = { name, verb, NULL, NULL };
    struct timespec start;
    struct timespec now;
    struct timespec pause = { 0, 100000000L };
    pid_t child;
    pid_t waited;
    int status = 0;

    if ((timeout_seconds == 0U) || ((radio != NULL) && !known_radio(radio))) {
        errno = EINVAL;
        return -1;
    }
    if (radio != NULL) {
        (void)snprintf(radio_copy, sizeof(radio_copy), "%s", radio);
        argv[2] = radio_copy;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) return -1;
    child = fork();
    if (child < 0) return -1;
    if (child == 0) run_child(argv);

    for (;;) {
        waited = waitpid(child, &status, WNOHANG);
        if (waited == child) break;
        if ((waited < 0) && (errno != EINTR)) return -1;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) now = start;
        if ((now.tv_sec - start.tv_sec) >= (time_t)timeout_seconds) {
            (void)kill(-child, SIGKILL);
            (void)kill(child, SIGKILL);
            (void)waitpid(child, &status, 0);
            errno = ETIMEDOUT;
            return -1;
        }
        (void)nanosleep(&pause, NULL);
    }
    if (!WIFEXITED(status) || (WEXITSTATUS(status) != 0)) {
        errno = EIO;
        return -1;
    }
    return 0;
}

static bool safe_text(const char *value, size_t minimum, size_t maximum)
{
    size_t length;
    size_t index;
    if (value == NULL) return false;
    length = strnlen(value, maximum + 1U);
    if ((length < minimum) || (length > maximum)) return false;
    for (index = 0U; index < length; index++) {
        unsigned char character = (unsigned char)value[index];
        if ((character < 0x20U) || (character > 0x7eU) || (strchr("\"$`\\", character) != NULL)) return false;
    }
    return true;
}

bool rb_wifi_ssid_ok(const char *ssid)
{
    return safe_text(ssid, 1U, RB_WIFI_SSID_MAX);
}

bool rb_wifi_password_ok(const char *password)
{
    return safe_text(password, RB_WIFI_PASSWORD_MIN, RB_WIFI_PASSWORD_MAX);
}

static int unix_address(struct sockaddr_un *address, const char *directory,
                        const char *name, long suffix)
{
    int written;
    (void)memset(address, 0, sizeof(*address));
    address->sun_family = AF_UNIX;
    written = (suffix < 0L)
        ? snprintf(address->sun_path, sizeof(address->sun_path), "%s/%s", directory, name)
        : snprintf(address->sun_path, sizeof(address->sun_path), "%s/%s%ld", directory, name, suffix);
    if ((written < 0) || ((size_t)written >= sizeof(address->sun_path))) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static int find_status_ssid(const char *reply, char *out, size_t out_size)
{
    static const char key[] = "ssid[0]=";
    const char *value = (strncmp(reply, key, sizeof(key) - 1U) == 0) ? reply : strstr(reply, "\nssid[0]=");
    size_t length;
    if (value == NULL) { errno = ENOENT; return -1; }
    value = strchr(value, '=') + 1;
    length = strcspn(value, "\n");
    if (length >= out_size) { errno = EOVERFLOW; return -1; }
    (void)memcpy(out, value, length);
    out[length] = '\0';
    return 0;
}

int rb_wifi_live_ssid(const char *ifname, char *out, size_t out_size)
{
    static const char request[] = "STATUS";
    struct sockaddr_un local;
    struct sockaddr_un remote;
    struct timeval timeout = { RB_HOSTAPD_REPLY_SECONDS, 0 };
    char reply[4096];
    ssize_t count = -1;
    int socket_fd;
    int saved;

    if ((out == NULL) || (out_size == 0U) || (rb_wifi_target_find(ifname) == NULL)) {
        errno = EINVAL;
        return -1;
    }
    if ((unix_address(&local, RB_WIFI_CLIENT_DIR, "router-agent-hostapd-", (long)getpid()) != 0) ||
        (unix_address(&remote, RB_HOSTAPD_CTRL_DIR, ifname, -1L) != 0)) return -1;

    socket_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (socket_fd < 0) return -1;
    (void)fcntl(socket_fd, F_SETFD, FD_CLOEXEC);
    (void)unlink(local.sun_path);
    if ((bind(socket_fd, (const struct sockaddr *)&local, sizeof(local)) == 0) &&
        (setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0) &&
        (sendto(socket_fd, request, sizeof(request) - 1U, 0,
                (const struct sockaddr *)&remote, sizeof(remote)) >= 0)) {
        count = recv(socket_fd, reply, sizeof(reply) - 1U, 0);
    }
    saved = errno;
    (void)unlink(local.sun_path);
    (void)close(socket_fd);
    if (count < 0) { errno = saved; return -1; }
    reply[count] = '\0';
    return find_status_ssid(reply, out, out_size);
}

#define RB_WIFI_SYNC_FIRST_SECONDS 3U   /* normal quick setting: both agree at once */
#define RB_WIFI_SYNC_RETRY_SECONDS 30U  /* after a full down/up of one radio (~22 s measured) */

/* SSID the driver itself is beaconing (what phones see), like iwconfig. */
static int driver_ssid(const char *ifname, char *out, size_t out_size)
{
    struct iwreq request;
    char essid[IW_ESSID_MAX_SIZE + 1]; /* +1: always NUL-terminated */
    size_t length;
    int fd;
    int result;

    (void)memset(&request, 0, sizeof(request));
    (void)memset(essid, 0, sizeof(essid));
    (void)snprintf(request.ifr_ifrn.ifrn_name, sizeof(request.ifr_ifrn.ifrn_name), "%s", ifname);
    request.u.essid.pointer = essid;
    request.u.essid.length = IW_ESSID_MAX_SIZE;
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    result = ioctl(fd, SIOCGIWESSID, &request);
    (void)close(fd);
    if (result != 0) return -1;
    length = strnlen(essid, IW_ESSID_MAX_SIZE); /* driver may or may not count the NUL */
    if (length >= out_size) { errno = EOVERFLOW; return -1; }
    (void)memcpy(out, essid, length);
    out[length] = '\0';
    return 0;
}

/* True once hostapd and the driver report the same SSID; polled each second up to `seconds`. */
static bool radio_in_sync(const rb_wifi_target_t *target, unsigned int seconds)
{
    char from_hostapd[RB_WIFI_SSID_MAX + 1U];
    char from_driver[RB_WIFI_SSID_MAX + 1U];
    const struct timespec second = { 1, 0 };
    unsigned int waited = 0U;
    for (;;) {
        if ((rb_wifi_live_ssid(target->section, from_hostapd, sizeof(from_hostapd)) == 0) &&
            (driver_ssid(target->section, from_driver, sizeof(from_driver)) == 0) &&
            (strcmp(from_hostapd, from_driver) == 0)) return true;
        if (waited++ >= seconds) return false;
        (void)nanosleep(&second, NULL);
    }
}

int rb_wifi_reload_checked(const char *radio, unsigned int timeout_seconds)
{
    size_t index;
    if (rb_wifi_reload(radio, timeout_seconds) != 0) return -1;
    for (index = 0U; index < (sizeof(targets) / sizeof(targets[0])); index++) {
        const rb_wifi_target_t *target = &targets[index];
        if ((radio != NULL) && (strcmp(radio, target->radio) != 0)) continue; /* not reloaded */
        if (radio_in_sync(target, RB_WIFI_SYNC_FIRST_SECONDS)) continue;
        /* Quick setting left the driver behind. The .dat no longer differs from the
         * last applied one, so /sbin/wifi does a full down/up of this radio only. */
        if (rb_wifi_reload(target->radio, timeout_seconds) != 0) return -1;
        if (!radio_in_sync(target, RB_WIFI_SYNC_RETRY_SECONDS)) { errno = EIO; return -1; }
    }
    return 0;
}
