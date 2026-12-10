#include "router_tool_api.h"

#include <stdio.h>

static int stub_ok(const char *name, char *output, size_t output_size)
{
    int written = snprintf(output, output_size,
                           "{\"status\":\"ok\",\"data\":{\"tool\":\"%s\"}}", name);
    return ((written < 0) || ((size_t)written >= output_size)) ? -1 : 0;
}

int router_tool_traffic_stats(const char *argument, char *output, size_t output_size)
{ (void)argument; return stub_ok("traffic_stats", output, output_size); }
int router_tool_network_get(const char *argument, char *output, size_t output_size)
{ (void)argument; return stub_ok("network_get", output, output_size); }
int router_tool_network_list(const char *argument, char *output, size_t output_size)
{ (void)argument; return stub_ok("network_list", output, output_size); }
int router_tool_wifi_get(const char *argument, char *output, size_t output_size)
{ (void)argument; return stub_ok("wifi_get", output, output_size); }
int router_tool_route_info(const char *argument, char *output, size_t output_size)
{ (void)argument; return stub_ok("route_info", output, output_size); }
