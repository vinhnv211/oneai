#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "router_tool_api.h"

static void run_case(const char *name, const char *json)
{
    char out[8192];
    (void)memset(out, 0, sizeof(out));
    int rc = router_tool_network_set_preview(json, out, sizeof(out));
    printf("=== TEST: %s ===\n", name);
    printf("return: %d\n", rc);
    printf("output:\n%s\n", out);
}

int main(void)
{
    char assertion_output[8192];
    router_test_backend_reset();
    if ((router_tool_network_set_preview(
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"192.168.1.5\",\"netmask\":\"255.255.255.0\",\"gateway\":\"192.168.1.1\"}",
             assertion_output, sizeof(assertion_output)) != 0) ||
        (strstr(assertion_output, "\"before\":\"192.168.1.1\"") == NULL) ||
        (strstr(assertion_output, "\"after\":\"192.168.1.5\"") == NULL)) {
        (void)fprintf(stderr, "meaningful preview diff assertion failed: %s\n", assertion_output);
        return 1;
    }
    if (router_tool_network_set_preview(
            "{\"interface\":\"wan\",\"proto\":\"dhcp\",\"ipaddr\":\"\",\"netmask\":\"\",\"gateway\":\"\"}",
            assertion_output, sizeof(assertion_output)) == 0) {
        (void)fputs("disallowed section unexpectedly accepted\n", stderr);
        return 1;
    }
    /* Valid static */
    run_case("valid_static",
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"192.168.1.5\",\"netmask\":\"255.255.255.0\",\"gateway\":\"192.168.1.1\"}");

    /* Valid dhcp */
    run_case("valid_dhcp",
             "{\"interface\":\"lan\",\"proto\":\"dhcp\",\"ipaddr\":\"\",\"netmask\":\"\",\"gateway\":\"\"}");

    run_case("disallowed_section",
             "{\"interface\":\"wan\",\"proto\":\"dhcp\",\"ipaddr\":\"\",\"netmask\":\"\",\"gateway\":\"\"}");

    /* Malformed JSON */
    run_case("malformed_json", "{not a json}");

    /* Extra field */
    run_case("extra_field",
             "{\"interface\":\"lan\",\"proto\":\"dhcp\",\"ipaddr\":\"\",\"netmask\":\"\",\"gateway\":\"\",\"extra\":\"x\"}");

    /* Invalid proto */
    run_case("invalid_proto",
             "{\"interface\":\"lan\",\"proto\":\"bogus\",\"ipaddr\":\"\",\"netmask\":\"\",\"gateway\":\"\"}");

    /* Static missing ip */
    run_case("static_missing_ip",
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"\",\"netmask\":\"255.255.255.0\",\"gateway\":\"\"}");

    /* Static missing netmask */
    run_case("static_missing_netmask",
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"192.168.1.5\",\"netmask\":\"\",\"gateway\":\"\"}");

    /* Invalid IP */
    run_case("invalid_ip",
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"999.999.999.999\",\"netmask\":\"255.255.255.0\",\"gateway\":\"\"}");

    /* Invalid netmask */
    run_case("invalid_netmask",
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"192.168.1.5\",\"netmask\":\"255.0.255.0\",\"gateway\":\"\"}");

    /* Invalid gateway */
    run_case("invalid_gateway",
             "{\"interface\":\"lan\",\"proto\":\"static\",\"ipaddr\":\"192.168.1.5\",\"netmask\":\"255.255.255.0\",\"gateway\":\"not_an_ip\"}");

    return 0;
}
