#include "wifi_uci.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

int rb_wifi_section_check(const rb_wifi_target_t *target, const rb_wifi_section_t *section,
                          bool setting_password)
{
    if ((target == NULL) || (section == NULL)) { errno = EINVAL; return -1; }
    if ((strcmp(section->device, target->device) != 0) || (strcmp(section->mode, "ap") != 0) ||
        (strcmp(section->disabled, "1") == 0) ||
        (setting_password && ((section->encryption[0] == '\0') ||
                              (strcmp(section->encryption, "none") == 0)))) {
        errno = EPERM;
        return -1;
    }
    return 0;
}

bool rb_wifi_uses_sae_password(const rb_wifi_section_t *section)
{
    return (section != NULL) && (strcmp(section->sae, "1") == 0);
}

#ifndef ROUTER_AGENT_TEST_BACKEND
#include <uci.h>

/* uci_lookup_ptr() splits path in place and the result points into it, so each
 * helper keeps its own buffer and finishes its work before returning. */
static int make_path(char *path, size_t size, const char *section, const char *option)
{
    int written = snprintf(path, size, "wireless.%s.%s", section, option);
    if ((written < 0) || ((size_t)written >= size)) { errno = ENAMETOOLONG; return -1; }
    return 0;
}

static int read_option(struct uci_context *context, const char *section, const char *option,
                       char *out, size_t size)
{
    struct uci_ptr pointer;
    char path[64];
    int written;
    out[0] = '\0';
    if (make_path(path, sizeof(path), section, option) != 0) return -1;
    (void)memset(&pointer, 0, sizeof(pointer));
    if ((uci_lookup_ptr(context, &pointer, path, false) != UCI_OK) || (pointer.o == NULL) ||
        (pointer.o->type != UCI_TYPE_STRING) || (pointer.o->v.string == NULL)) return 0;
    written = snprintf(out, size, "%s", pointer.o->v.string);
    if ((written < 0) || ((size_t)written >= size)) { out[0] = '\0'; errno = EOVERFLOW; return -1; }
    return 0;
}

static int set_option(struct uci_context *context, const char *section, const char *option,
                      const char *value)
{
    struct uci_ptr pointer;
    char path[64];
    if (make_path(path, sizeof(path), section, option) != 0) return -1;
    (void)memset(&pointer, 0, sizeof(pointer));
    if (uci_lookup_ptr(context, &pointer, path, false) != UCI_OK) return -1;
    pointer.value = value;
    return (uci_set(context, &pointer) == UCI_OK) ? 0 : -1;
}

static int native_read(void *private_data, const rb_wifi_target_t *target, rb_wifi_section_t *out)
{
    struct uci_context *context;
    struct uci_package *package = NULL;
    int result = -1;
    (void)private_data;
    if ((out == NULL) || (target == NULL) || (rb_wifi_target_find(target->section) != target)) {
        errno = EINVAL;
        return -1;
    }
    (void)memset(out, 0, sizeof(*out));
    context = uci_alloc_context();
    if (context == NULL) return -1;
    if ((uci_load(context, "wireless", &package) == UCI_OK) &&
        (read_option(context, target->section, "device", out->device, sizeof(out->device)) == 0) &&
        (read_option(context, target->section, "mode", out->mode, sizeof(out->mode)) == 0) &&
        (read_option(context, target->section, "disabled", out->disabled, sizeof(out->disabled)) == 0) &&
        (read_option(context, target->section, "encryption", out->encryption, sizeof(out->encryption)) == 0) &&
        (read_option(context, target->section, "sae", out->sae, sizeof(out->sae)) == 0) &&
        (read_option(context, target->section, "ssid", out->ssid, sizeof(out->ssid)) == 0)) {
        result = 0;
    }
    if (package != NULL) uci_unload(context, package);
    uci_free_context(context);
    return result;
}

static int native_commit(void *private_data, const rb_wifi_target_t *target, const char *ssid,
                         const char *password, bool set_sae_password)
{
    struct uci_context *context;
    struct uci_package *package = NULL;
    int result = -1;
    (void)private_data;
    if ((target == NULL) || (rb_wifi_target_find(target->section) != target) ||
        ((ssid == NULL) && (password == NULL)) ||
        ((ssid != NULL) && !rb_wifi_ssid_ok(ssid)) ||
        ((password != NULL) && !rb_wifi_password_ok(password))) {
        errno = EINVAL;
        return -1;
    }
    context = uci_alloc_context();
    if (context == NULL) return -1;
    if (uci_load(context, "wireless", &package) == UCI_OK) {
        if (((ssid == NULL) || (set_option(context, target->section, "ssid", ssid) == 0)) &&
            ((password == NULL) || (set_option(context, target->section, "key", password) == 0)) &&
            ((password == NULL) || !set_sae_password ||
             (set_option(context, target->section, "sae_password", password) == 0)) &&
            (uci_save(context, package) == UCI_OK) &&
            (uci_commit(context, &package, false) == UCI_OK)) {
            result = 0;
        } else {
            (void)uci_revert(context, &((struct uci_ptr){ .p = package }));
        }
    }
    if (package != NULL) uci_unload(context, package);
    uci_free_context(context);
    return result;
}

const rb_wifi_uci_ops_t rb_wifi_uci_native_ops = { native_read, native_commit };
#endif
