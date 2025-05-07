/* SPDX-License-Identifier: MIT */
#ifndef LAB_MQTT_H
#define LAB_MQTT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ENERGY_NODE_ID_LENGTH 12u
#define ENERGY_NODE_TOPIC_LENGTH 48u

bool lab_broker_uri_valid(const char *uri);
bool lab_node_identity(char *id, size_t size, const uint8_t mac[6]);
bool lab_telemetry_topic(char *topic, size_t size, const char *id);

#endif
