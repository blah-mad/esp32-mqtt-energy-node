/* SPDX-License-Identifier: MIT */
#include "energy.h"

#include <inttypes.h>
#include <stdio.h>

void energy_retry_init(energy_retry_t *r, uint32_t first_ms, uint32_t maximum_ms)
{
    r->first_ms = first_ms;
    r->maximum_ms = maximum_ms >= first_ms ? maximum_ms : first_ms;
    energy_retry_reset(r);
}

void energy_retry_reset(energy_retry_t *r)
{
    r->window_ms = r->first_ms;
    r->allowed_at_ms = 0;
}

void energy_retry_defer(energy_retry_t *r, uint64_t now_ms)
{
    r->allowed_at_ms = UINT64_MAX - now_ms < r->window_ms ? UINT64_MAX : now_ms + r->window_ms;
    const uint64_t next = (uint64_t)r->window_ms * 2u;
    r->window_ms = next > r->maximum_ms ? r->maximum_ms : (uint32_t)next;
}

bool energy_retry_ready(const energy_retry_t *r, uint64_t now_ms)
{
    return now_ms >= r->allowed_at_ms;
}

void energy_node_init(energy_node_t *node, uint32_t boot_id, uint64_t now_ms)
{
    energy_node_init_period(node, boot_id, now_ms, ENERGY_SAMPLE_PERIOD_MS);
}

void energy_node_init_period(energy_node_t *node, uint32_t boot_id, uint64_t now_ms,
                             uint32_t sample_period_ms)
{
    *node = (energy_node_t){.boot_id = boot_id, .next_sequence = 1,
                            .next_sample_ms = now_ms, .inflight_id = -1};
    node->sample_period_ms = sample_period_ms > 0u ? sample_period_ms : ENERGY_SAMPLE_PERIOD_MS;
    energy_retry_init(&node->publish_retry, 500, 8000);
}

bool energy_node_capture(energy_node_t *node, uint64_t now_ms,
                         energy_read_fn read, void *context)
{
    if (now_ms < node->next_sample_ms) {
        return false;
    }
    const uint64_t missed = (now_ms - node->next_sample_ms) / node->sample_period_ms;
    node->missed_periods += missed;
    node->next_sequence += missed;
    /* Stay on the original cadence, but never fabricate a catch-up burst. */
    node->next_sample_ms = now_ms + node->sample_period_ms -
        (now_ms - node->next_sample_ms) % node->sample_period_ms;
    const uint64_t sequence = node->next_sequence++;
    if (node->count == ENERGY_QUEUE_CAPACITY) {
        ++node->dropped;
        return false;
    }
    energy_reading_t reading = {0};
    if (!read(context, sequence, &reading) || reading.voltage_mv > 1000000u ||
        (reading.source != ENERGY_SYNTHETIC && reading.source != ENERGY_METER)) {
        ++node->sensor_failures;
        return false;
    }
    const size_t tail = (node->front + node->count) % ENERGY_QUEUE_CAPACITY;
    node->queue[tail] = (energy_sample_t){
        .sequence = sequence, .uptime_ms = now_ms,
        .power_w = reading.power_w, .voltage_mv = reading.voltage_mv, .source = reading.source,
    };
    ++node->count;
    return true;
}

bool energy_synthetic_read(void *context, uint64_t sequence, energy_reading_t *reading)
{
    (void)context;
    *reading = (energy_reading_t){
        .power_w = (uint16_t)(95u + (sequence % 55u) * 7u),
        .voltage_mv = (uint32_t)(229000u + (sequence % 13u) * 125u),
    };
    return true;
}

void energy_node_broker(energy_node_t *node, bool connected)
{
    node->broker_up = connected;
    /* The ESP-MQTT outbox owns retransmission of an accepted QoS 1 message. */
}

int energy_format(char *buffer, size_t length, uint32_t boot_id, const energy_sample_t *sample)
{
    const char *source = sample->source == ENERGY_METER ? "meter" : "synthetic";
    return snprintf(buffer, length,
        "{\"schema\":1,\"source\":\"%s\",\"boot_id\":\"%08" PRIx32
        "\",\"seq\":%" PRIu64 ",\"uptime_ms\":%" PRIu64 ",\"power_w\":%" PRIu16
        ",\"voltage_mv\":%" PRIu32 "}",
        source, boot_id, sample->sequence, sample->uptime_ms, sample->power_w, sample->voltage_mv);
}

bool energy_node_send(energy_node_t *node, uint64_t now_ms, energy_publish_fn publish, void *context)
{
    if (!node->broker_up || node->count == 0 || node->inflight_id > 0 ||
        !energy_retry_ready(&node->publish_retry, now_ms)) {
        return false;
    }
    char payload[192];
    const int length = energy_format(payload, sizeof payload, node->boot_id,
                                     &node->queue[node->front]);
    if (length < 0 || (size_t)length >= sizeof payload) {
        energy_retry_defer(&node->publish_retry, now_ms);
        return false;
    }
    const int id = publish(context, payload, (size_t)length);
    if (id <= 0) {
        energy_retry_defer(&node->publish_retry, now_ms);
        return false;
    }
    node->inflight_id = id;
    energy_retry_reset(&node->publish_retry);
    return true;
}

bool energy_node_ack(energy_node_t *node, int message_id)
{
    if (message_id <= 0 || node->count == 0 || node->inflight_id != message_id) {
        return false;
    }
    node->front = (node->front + 1u) % ENERGY_QUEUE_CAPACITY;
    --node->count;
    ++node->acknowledged;
    node->inflight_id = -1;
    return true;
}

bool energy_node_expire(energy_node_t *node, int message_id, uint64_t now_ms)
{
    if (message_id <= 0 || node->inflight_id != message_id) {
        return false;
    }
    node->inflight_id = -1;
    energy_retry_defer(&node->publish_retry, now_ms);
    return true;
}
