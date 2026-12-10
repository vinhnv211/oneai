#define _POSIX_C_SOURCE 200809L
#include "wifi_uci.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(void)
{
    const rb_wifi_target_t *rax0 = rb_wifi_target_find("rax0");
    const rb_wifi_target_t *ra0 = rb_wifi_target_find("ra0");
    const rb_wifi_section_t good = { "MT7993_1_1", "ap", "0", "sae-mixed", "1", "Oneai-test" };
    rb_wifi_section_t section;

    CHECK(rax0 != NULL && ra0 != NULL);
    CHECK(rb_wifi_section_check(rax0, &good, true) == 0);
    CHECK(rb_wifi_section_check(rax0, &good, false) == 0);
    CHECK(rb_wifi_section_check(NULL, &good, false) != 0 && errno == EINVAL);
    CHECK(rb_wifi_section_check(rax0, NULL, false) != 0 && errno == EINVAL);

    /* rax0's options checked against ra0's table entry: wrong device. */
    CHECK(rb_wifi_section_check(ra0, &good, false) != 0 && errno == EPERM);

    /* Missing section reads back as empty strings: wrong device. */
    (void)memset(&section, 0, sizeof(section));
    CHECK(rb_wifi_section_check(rax0, &section, false) != 0 && errno == EPERM);

    /* Station (apcli) and disabled sections are refused. */
    section = good; (void)snprintf(section.mode, sizeof(section.mode), "sta");
    CHECK(rb_wifi_section_check(rax0, &section, false) != 0 && errno == EPERM);
    section = good; (void)snprintf(section.disabled, sizeof(section.disabled), "1");
    CHECK(rb_wifi_section_check(rax0, &section, false) != 0 && errno == EPERM);

    /* An open network can be renamed but has no password to change. */
    section = good; (void)snprintf(section.encryption, sizeof(section.encryption), "none");
    CHECK(rb_wifi_section_check(rax0, &section, false) == 0);
    CHECK(rb_wifi_section_check(rax0, &section, true) != 0 && errno == EPERM);
    section = good; section.encryption[0] = '\0';
    CHECK(rb_wifi_section_check(rax0, &section, true) != 0 && errno == EPERM);

    /* sae_password is written only when sae is "1". */
    CHECK(rb_wifi_uses_sae_password(&good));
    section = good; (void)snprintf(section.sae, sizeof(section.sae), "0");
    CHECK(!rb_wifi_uses_sae_password(&section));
    section = good; section.sae[0] = '\0';
    CHECK(!rb_wifi_uses_sae_password(&section));
    CHECK(!rb_wifi_uses_sae_password(NULL));

    puts("test_wifi_uci: OK");
    return 0;
}
