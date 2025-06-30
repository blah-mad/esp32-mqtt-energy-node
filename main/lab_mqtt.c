/* SPDX-License-Identifier: MIT */
#include "lab_mqtt.h"

#include <stdio.h>
#include <string.h>

bool lab_broker_uri_valid(const char *uri)
{
    /* A deliberately narrow URI grammar: MQTT, IPv4 address, explicit port. */
    if (!uri || strncmp(uri, "mqtt://", 7u) != 0) {
        return false;
    }
    const char *p = uri + 7;
    uint32_t octets[4];
    for (size_t i = 0; i < 4; ++i) {
        const char *start = p;
        octets[i] = 0;
        while (*p >= '0' && *p <= '9') {
            if (p - start >= 3) {
                return false;
            }
            octets[i] = octets[i] * 10u + (uint32_t)(*p++ - '0');
        }
        if (p == start || (p - start > 1 && *start == '0') || octets[i] > 255u || *p++ != (i == 3 ? ':' : '.')) {
            return false;
        }
    }
    const bool private_ipv4 = octets[0] == 10u ||
        (octets[0] == 172u && octets[1] >= 16u && octets[1] <= 31u) ||
        (octets[0] == 192u && octets[1] == 168u);
    if (!private_ipv4) {
        return false;
    }
    const char *start = p;
    uint32_t port = 0;
    while (*p >= '0' && *p <= '9') {
        if (p - start >= 5) {
            return false;
        }
        port = port * 10u + (uint32_t)(*p++ - '0');
    }
    return p != start && (p - start == 1 || *start != '0') && *p == '\0' &&
        port >= 1u && port <= 65535u;
}

bool lab_node_identity(char *id, size_t size, const uint8_t mac[6])
{
    const int n = snprintf(id, size, "%02x%02x%02x%02x%02x%02x",
                           (unsigned)mac[0], (unsigned)mac[1], (unsigned)mac[2],
                           (unsigned)mac[3], (unsigned)mac[4], (unsigned)mac[5]);
    return n == (int)ENERGY_NODE_ID_LENGTH && (size_t)n < size;
}

bool lab_telemetry_topic(char *topic, size_t size, const char *id)
{
    if (strlen(id) != ENERGY_NODE_ID_LENGTH || strspn(id, "0123456789abcdef") != ENERGY_NODE_ID_LENGTH) {
        return false;
    }
    const int n = snprintf(topic, size, "demo/energy/%s/telemetry", id);
    return n > 0 && (size_t)n < size;
}
