/* SPDX-License-Identifier: MIT */
#include "energy.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    int next_packet_id;
} console_transport_t;

static int publish_json(void *context, const char *payload, size_t length)
{
    console_transport_t *transport = context;
    if (fwrite(payload, 1, length, stdout) != length || fputc('\n', stdout) == EOF) {
        return -1;
    }
    return transport->next_packet_id++;
}

int main(void)
{
    energy_node_t node;
    console_transport_t transport = {.next_packet_id = 1};
    energy_node_init(&node, 42, 0);

    /* 200 seconds of synthetic uptime, with a 40-sample outage and no wall clock sleeps. */
    for (uint64_t i = 0; i < 40u; ++i) {
        (void)energy_node_capture(&node, i * ENERGY_SAMPLE_PERIOD_MS, energy_synthetic_read, NULL);
    }
    energy_node_broker(&node, true);
    while (node.count > 0u) {
        if (!energy_node_send(&node, 200000u, publish_json, &transport) ||
            !energy_node_ack(&node, transport.next_packet_id - 1)) {
            return EXIT_FAILURE;
        }
    }
    fprintf(stderr, "simulated PUBACKs=%" PRIu64 " dropped=%" PRIu64 "\n",
            node.acknowledged, node.dropped);
    return fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
