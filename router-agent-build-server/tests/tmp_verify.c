#include <stdio.h>
#include <string.h>
#include "../src/tools/rollback/network_plan.h"

int main(void) {
    rb_network_plan_t plan;
    rb_network_request_t request = {"lan", "static", "192.168.1.10", "255.255.255.0", "192.168.1.1"};
    memset(&plan, 0, sizeof(plan));
    plan.scope = RB_SCOPE_NETWORK;
    for (int i = 0; i < RB_NETWORK_PLAN_TOKEN_HEX_LEN; ++i) plan.token[i] = 'a';
    plan.token[RB_NETWORK_PLAN_TOKEN_HEX_LEN] = '\0';
    plan.state = RB_NETWORK_PLAN_STATE_UNUSED;
    strcpy(plan.request.interface, "lan");
    strcpy(plan.request.proto, "static");
    strcpy(plan.request.ipaddr, "192.168.1.10");
    strcpy(plan.request.netmask, "255.255.255.0");
    strcpy(plan.request.gateway, "192.168.1.1");

    int r = rb_network_plan_verify_request(&plan, &request);
    printf("rb_network_plan_verify_request returned %d errno=%d\n", r, r==0?0:errno);
    return 0;
}
