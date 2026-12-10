#define _POSIX_C_SOURCE 200809L
#include "wifi_backend.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

/* Fake hostapd: answers STATUS requests with the given replies, then stays silent. */
static void fake_hostapd(int socket_fd)
{
    static const char *const replies[] = {
        "state=ENABLED\nphy=mt7993\nssid[0]=Oneai-test\nbssid[0]=00:11:22:33:44:55\n",
        "state=ENABLED\nbssid[0]=00:11:22:33:44:55\n"
    };
    size_t index;
    for (index = 0U; index < (sizeof(replies) / sizeof(replies[0])); index++) {
        char request[64];
        struct sockaddr_un peer;
        socklen_t peer_length = sizeof(peer);
        const char *reply;
        ssize_t count = recvfrom(socket_fd, request, sizeof(request) - 1U, 0,
                                 (struct sockaddr *)&peer, &peer_length);
        if (count < 0) _exit(1);
        request[count] = '\0';
        reply = (strcmp(request, "STATUS") == 0) ? replies[index] : "FAIL\n";
        (void)sendto(socket_fd, reply, strlen(reply), 0, (struct sockaddr *)&peer, peer_length);
    }
    for (;;) (void)pause();
}

int main(void)
{
    char ssid32[RB_WIFI_SSID_MAX + 2U];
    char password[RB_WIFI_PASSWORD_MAX + 2U];
    char live[RB_WIFI_SSID_MAX + 1U];
    struct sockaddr_un address;
    int socket_fd;
    pid_t child;

    /* SSID: 1..32 printable ASCII, none of " $ ` \ */
    CHECK(rb_wifi_ssid_ok("Oneai-test"));
    CHECK(rb_wifi_ssid_ok("My Wifi (2.4G) #1"));
    CHECK(!rb_wifi_ssid_ok(""));
    CHECK(!rb_wifi_ssid_ok(NULL));
    (void)memset(ssid32, 'a', sizeof(ssid32));
    ssid32[32] = '\0';
    CHECK(rb_wifi_ssid_ok(ssid32));
    ssid32[32] = 'a'; ssid32[33] = '\0';
    CHECK(!rb_wifi_ssid_ok(ssid32));
    CHECK(!rb_wifi_ssid_ok("a\"b"));
    CHECK(!rb_wifi_ssid_ok("a$(reboot)"));
    CHECK(!rb_wifi_ssid_ok("a`reboot`"));
    CHECK(!rb_wifi_ssid_ok("a\\b"));
    CHECK(!rb_wifi_ssid_ok("a\tb"));
    CHECK(!rb_wifi_ssid_ok("Nh\xc3\xa0"));

    /* Password: 8..63 printable ASCII, none of " $ ` \ */
    CHECK(rb_wifi_password_ok("12345678"));
    CHECK(rb_wifi_password_ok("pass word!@#%^&*()"));
    CHECK(!rb_wifi_password_ok("1234567"));
    CHECK(!rb_wifi_password_ok(NULL));
    (void)memset(password, 'p', sizeof(password));
    password[63] = '\0';
    CHECK(rb_wifi_password_ok(password));
    password[63] = 'p'; password[64] = '\0';
    CHECK(!rb_wifi_password_ok(password));
    CHECK(!rb_wifi_password_ok("abc$HOME123"));
    CHECK(!rb_wifi_password_ok("abc\"defgh"));

    /* Live SSID through a fake hostapd control socket. */
    CHECK(rb_wifi_live_ssid("ra2", live, sizeof(live)) != 0 && errno == EINVAL);
    CHECK(rb_wifi_live_ssid("ra0", live, sizeof(live)) != 0);   /* no socket for ra0 */
    (void)unlink(RB_HOSTAPD_CTRL_DIR "/rax0");
    socket_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    CHECK(socket_fd >= 0);
    (void)memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    (void)snprintf(address.sun_path, sizeof(address.sun_path), "%s/rax0", RB_HOSTAPD_CTRL_DIR);
    CHECK(bind(socket_fd, (struct sockaddr *)&address, sizeof(address)) == 0);
    child = fork();
    CHECK(child >= 0);
    if (child == 0) fake_hostapd(socket_fd);
    (void)close(socket_fd);

    CHECK(rb_wifi_live_ssid("rax0", live, sizeof(live)) == 0);
    CHECK(strcmp(live, "Oneai-test") == 0);
    CHECK(rb_wifi_live_ssid("rax0", live, sizeof(live)) != 0 && errno == ENOENT);
    CHECK(rb_wifi_live_ssid("rax0", live, sizeof(live)) != 0 &&
          (errno == EAGAIN || errno == EWOULDBLOCK));

    (void)kill(child, SIGKILL);
    (void)waitpid(child, NULL, 0);
    (void)unlink(RB_HOSTAPD_CTRL_DIR "/rax0");
    puts("test_wifi_backend: OK");
    return 0;
}
