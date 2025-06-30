/* SPDX-License-Identifier: MIT */
#ifndef ENERGY_H
#define ENERGY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ENERGY_QUEUE_CAPACITY 32u
#define ENERGY_SAMPLE_PERIOD_MS 5000u

typedef enum { ENERGY_SYNTHETIC = 0, ENERGY_METER = 1 } energy_source_t;

typedef struct {
    uint64_t sequence;
    uint64_t uptime_ms;
    uint16_t power_w;
    uint32_t voltage_mv;
    energy_source_t source;
} energy_sample_t;

typedef struct {
    uint16_t power_w;
    uint32_t voltage_mv;
    energy_source_t source;
} energy_reading_t;

/* Called at most once per period; return false for unavailable data.
 * Voltages over 1,000,000 mV are rejected; 0 is valid when explicitly measured. */
typedef bool (*energy_read_fn)(void *context, uint64_t sequence, energy_reading_t *reading);

typedef struct {
    uint32_t first_ms;
    uint32_t maximum_ms;
    uint32_t window_ms;
    uint64_t allowed_at_ms;
} energy_retry_t;

void energy_retry_init(energy_retry_t *retry, uint32_t first_ms, uint32_t maximum_ms);
void energy_retry_reset(energy_retry_t *retry);
void energy_retry_defer(energy_retry_t *retry, uint64_t now_ms);
bool energy_retry_ready(const energy_retry_t *retry, uint64_t now_ms);

typedef struct {
    energy_sample_t queue[ENERGY_QUEUE_CAPACITY];
    size_t front;
    size_t count;
    uint64_t next_sequence;
    uint64_t next_sample_ms;
    uint64_t dropped;
    uint64_t missed_periods;
    uint64_t sensor_failures;
    uint64_t acknowledged;
    uint32_t boot_id;
    uint32_t sample_period_ms;
    int inflight_id;
    bool broker_up;
    energy_retry_t publish_retry;
} energy_node_t;

typedef int (*energy_publish_fn)(void *context, const char *payload, size_t length);

void energy_node_init(energy_node_t *node, uint32_t boot_id, uint64_t now_ms);
void energy_node_init_period(energy_node_t *node, uint32_t boot_id, uint64_t now_ms,
                             uint32_t sample_period_ms);
bool energy_node_capture(energy_node_t *node, uint64_t now_ms,
                         energy_read_fn read, void *context);
bool energy_synthetic_read(void *context, uint64_t sequence, energy_reading_t *reading);
void energy_node_broker(energy_node_t *node, bool connected);
bool energy_node_send(energy_node_t *node, uint64_t now_ms, energy_publish_fn publish, void *context);
bool energy_node_ack(energy_node_t *node, int message_id);
bool energy_node_expire(energy_node_t *node, int message_id, uint64_t now_ms);
int energy_format(char *buffer, size_t length, uint32_t boot_id, const energy_sample_t *sample);

#endif
