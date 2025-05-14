/* SPDX-License-Identifier: MIT */
#include "energy.h"
#include "lab_mqtt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned tests_passed;

#define EXPECT(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s failed: %s\n", __FILE__, __LINE__, __func__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

#define RUN(test) do { test(); ++tests_passed; printf("ok %u - %s\n", tests_passed, #test); } while (0)

static void fresh_node_is_offline_and_empty(void)
{
    energy_node_t node;
    energy_node_init(&node, 7u, 100u);
    EXPECT(!node.broker_up);
    EXPECT(node.count == 0);
    EXPECT(node.inflight_id == -1);
    EXPECT(node.next_sequence == 1u);
    EXPECT(node.next_sample_ms == 100u);
}

/* tests */

int main(void)
{
    puts("TAP version 13");
    RUN(fresh_node_is_offline_and_empty);
    /* registry */
    printf("1..%u\n", tests_passed);
    return EXIT_SUCCESS;
}
