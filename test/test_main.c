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

typedef struct {
    int result;
    unsigned calls;
    char payload[192];
} fake_broker_t;

static int publish_fake(void *context, const char *payload, size_t length)
{
    fake_broker_t *broker = context;
    EXPECT(length < sizeof broker->payload);
    memcpy(broker->payload, payload, length);
    broker->payload[length] = '\0';
    ++broker->calls;
    return broker->result;
}

static void no_publish_without_transport(void)
{
    energy_node_t n; fake_broker_t b = {.result = 1};
    energy_node_init(&n, 1, 0);
    EXPECT(energy_node_capture(&n, 0, energy_synthetic_read, NULL));
    EXPECT(!energy_node_send(&n, 0, publish_fake, &b));
    EXPECT(n.count == 1 && b.calls == 0);
}


static void sampling_follows_configured_cadence(void)
{
    energy_node_t n;
    energy_node_init(&n, 1, 200);
    EXPECT(!energy_node_capture(&n, 199, energy_synthetic_read, NULL));
    EXPECT(energy_node_capture(&n, 200, energy_synthetic_read, NULL));
    EXPECT(!energy_node_capture(&n, 5199, energy_synthetic_read, NULL));
    EXPECT(energy_node_capture(&n, 5200, energy_synthetic_read, NULL));
    EXPECT(n.count == 2 && n.queue[1].sequence == 2);
    EXPECT(n.queue[1].uptime_ms == 5200 && n.dropped == 0);
}


static void skipped_slots_remain_visible(void)
{
    energy_node_t n;
    energy_node_init(&n, 1, 0);
    EXPECT(energy_node_capture(&n, 16001, energy_synthetic_read, NULL));
    EXPECT(n.count == 1 && n.missed_periods == 3);
    EXPECT(n.queue[0].sequence == 4 && n.next_sample_ms == 20000);
    EXPECT(!energy_node_capture(&n, 16002, energy_synthetic_read, NULL));
}


static void offline_overflow_drops_newest(void)
{
    energy_node_t n;
    energy_node_init(&n, 1, 0);
    for (size_t i = 0; i < ENERGY_QUEUE_CAPACITY; ++i) {
        EXPECT(energy_node_capture(&n, i * ENERGY_SAMPLE_PERIOD_MS, energy_synthetic_read, NULL));
    }
    EXPECT(!energy_node_capture(&n, ENERGY_QUEUE_CAPACITY * ENERGY_SAMPLE_PERIOD_MS,
                                energy_synthetic_read, NULL));
    EXPECT(n.count == ENERGY_QUEUE_CAPACITY && n.dropped == 1);
    EXPECT(n.queue[n.front].sequence == 1 && n.next_sequence == ENERGY_QUEUE_CAPACITY + 2);
}


static void ring_wrap_keeps_sequence_order(void)
{
    energy_node_t n; fake_broker_t b = {.result = 1};
    energy_node_init(&n, 1, 0);
    energy_node_broker(&n, true);
    for (size_t i = 0; i < ENERGY_QUEUE_CAPACITY * 3; ++i) {
        const uint64_t now = i * ENERGY_SAMPLE_PERIOD_MS;
        EXPECT(energy_node_capture(&n, now, energy_synthetic_read, NULL));
        EXPECT(n.queue[n.front].sequence == i + 1);
        EXPECT(energy_node_send(&n, now, publish_fake, &b));
        EXPECT(energy_node_ack(&n, 1));
    }
    EXPECT(n.count == 0 && n.acknowledged == ENERGY_QUEUE_CAPACITY * 3);
    EXPECT(n.front == 0);
}

static void start_online(energy_node_t *n)
{
    energy_node_init(n, 1, 0);
    energy_node_broker(n, true);
    EXPECT(energy_node_capture(n, 0, energy_synthetic_read, NULL));
}

static void head_remains_until_matching_puback(void)
{
    energy_node_t n; fake_broker_t b = {.result = 17};
    start_online(&n);
    EXPECT(energy_node_send(&n, 0, publish_fake, &b));
    EXPECT(n.count == 1 && n.inflight_id == 17 && n.acknowledged == 0);
    EXPECT(!energy_node_send(&n, 100, publish_fake, &b));
    EXPECT(!energy_node_ack(&n, 16));
    EXPECT(energy_node_ack(&n, 17));
    EXPECT(n.count == 0 && n.acknowledged == 1);
}


static void duplicate_ack_cannot_remove_next_sample(void)
{
    energy_node_t n; fake_broker_t b = {.result = 123};
    start_online(&n);
    EXPECT(energy_node_capture(&n, 5000, energy_synthetic_read, NULL));
    EXPECT(energy_node_send(&n, 5000, publish_fake, &b));
    EXPECT(!energy_node_ack(&n, -1));
    EXPECT(energy_node_ack(&n, 123));
    EXPECT(!energy_node_ack(&n, 123));
    EXPECT(n.count == 1 && n.queue[n.front].sequence == 2);
}


static void reconnect_does_not_duplicate_outbox_enqueue(void)
{
    energy_node_t n; fake_broker_t b = {.result = 7};
    start_online(&n);
    EXPECT(energy_node_send(&n, 0, publish_fake, &b));
    energy_node_broker(&n, false);
    EXPECT(energy_node_capture(&n, 5000, energy_synthetic_read, NULL));
    energy_node_broker(&n, true);
    EXPECT(!energy_node_send(&n, 6000, publish_fake, &b) && b.calls == 1);
    EXPECT(energy_node_ack(&n, 7));
    b.result = 8;
    EXPECT(energy_node_send(&n, 6000, publish_fake, &b));
    EXPECT(strstr(b.payload, "\"seq\":2,") != NULL);
}


static void outbox_expiration_replays_identical_payload(void)
{
    energy_node_t n; fake_broker_t b = {.result = 3};
    char original[sizeof b.payload];
    start_online(&n);
    EXPECT(energy_node_send(&n, 0, publish_fake, &b));
    memcpy(original, b.payload, sizeof original);
    EXPECT(!energy_node_expire(&n, 4, 1000));
    EXPECT(energy_node_expire(&n, 3, 1000));
    EXPECT(!energy_node_ack(&n, 3));
    EXPECT(!energy_node_send(&n, 1499, publish_fake, &b));
    b.result = 4;
    EXPECT(energy_node_send(&n, 1500, publish_fake, &b));
    EXPECT(strcmp(b.payload, original) == 0 && energy_node_ack(&n, 4));
}


static void late_puback_can_complete_owned_sample(void)
{
    energy_node_t n; fake_broker_t b = {.result = 1};
    start_online(&n);
    EXPECT(energy_node_send(&n, 0, publish_fake, &b));
    energy_node_broker(&n, false);
    EXPECT(energy_node_ack(&n, 1));
    EXPECT(n.count == 0 && n.acknowledged == 1 && !n.broker_up);
}


static void publish_rejection_uses_capped_backoff(void)
{
    energy_node_t n; fake_broker_t b = {.result = -2};
    const uint64_t attempts[] = {0, 500, 1500, 3500, 7500, 15500, 23500};
    start_online(&n);
    for (size_t i = 0; i < sizeof attempts / sizeof attempts[0]; ++i) {
        if (i != 0) {
            EXPECT(!energy_node_send(&n, attempts[i] - 1, publish_fake, &b));
            EXPECT(b.calls == i);
        }
        EXPECT(!energy_node_send(&n, attempts[i], publish_fake, &b));
        EXPECT(b.calls == i + 1 && n.inflight_id == -1 && n.count == 1);
    }
}


static void accepted_publish_resets_backoff(void)
{
    energy_node_t n; fake_broker_t b = {.result = -1};
    start_online(&n);
    EXPECT(!energy_node_send(&n, 0, publish_fake, &b));
    EXPECT(!energy_node_send(&n, 500, publish_fake, &b));
    b.result = 17;
    EXPECT(energy_node_send(&n, 1500, publish_fake, &b));
    EXPECT(n.publish_retry.window_ms == 500);
    EXPECT(energy_node_expire(&n, 17, 1600));
    EXPECT(n.publish_retry.allowed_at_ms == 2100);
}

static bool unavailable(void *context, uint64_t sequence, energy_reading_t *reading)
{
    (void)context; (void)sequence; (void)reading;
    return false;
}

static void unavailable_meter_reading_is_not_fabricated(void)
{
    energy_node_t n;
    energy_node_init(&n, 1, 0);
    EXPECT(!energy_node_capture(&n, 0, unavailable, NULL));
    EXPECT(n.sensor_failures == 1 && n.count == 0);
    EXPECT(energy_node_capture(&n, 5000, energy_synthetic_read, NULL));
    EXPECT(n.queue[n.front].sequence == 2);
}

static bool given_reading(void *context, uint64_t sequence, energy_reading_t *reading)
{
    (void)sequence;
    *reading = *(const energy_reading_t *)context;
    return true;
}

static void meter_reading_limits(void)
{
    energy_node_t n;
    energy_reading_t r = {.power_w = 0, .voltage_mv = 0};
    energy_node_init(&n, 1, 0);
    EXPECT(energy_node_capture(&n, 0, given_reading, &r));
    EXPECT(n.queue[n.front].power_w == 0 && n.queue[n.front].voltage_mv == 0);
    r.voltage_mv = 1000000;
    EXPECT(energy_node_capture(&n, 5000, given_reading, &r));
    EXPECT(n.queue[1].voltage_mv == 1000000);
    r.voltage_mv++;
    EXPECT(!energy_node_capture(&n, 10000, given_reading, &r));
    EXPECT(n.count == 2 && n.sensor_failures == 1);
}


static void wire_payload_has_stable_names_and_types(void)
{
    char payload[192];
    const energy_sample_t s = {.sequence = 1, .uptime_ms = 5010, .power_w = 23, .voltage_mv = 231000};
    const char want[] = "{\"schema\":1,\"source\":\"synthetic\",\"boot_id\":\"0000002a\","
        "\"seq\":1,\"uptime_ms\":5010,\"power_w\":23,\"voltage_mv\":231000}";
    const int length = energy_format(payload, sizeof payload, 42, &s);
    EXPECT(length > 0 && (size_t)length == strlen(want));
    EXPECT(strcmp(payload, want) == 0);
}


static void wire_payload_reports_a_small_buffer(void)
{
    const energy_sample_t s = {.sequence = UINT64_MAX, .uptime_ms = UINT64_MAX,
        .power_w = UINT16_MAX, .voltage_mv = UINT32_MAX};
    char tiny[8], full[192];
    int total = energy_format(full, sizeof full, UINT32_MAX, &s);
    EXPECT(total > (int)sizeof tiny && total < (int)sizeof full);
    EXPECT(energy_format(tiny, sizeof tiny, UINT32_MAX, &s) == total);
    EXPECT(tiny[sizeof tiny - 1] == '\0');
}


static void retry_deadline_saturates(void)
{
    energy_retry_t r;
    energy_retry_init(&r, UINT32_MAX / 2 + 1, UINT32_MAX);
    EXPECT(energy_retry_ready(&r, 0));
    energy_retry_defer(&r, UINT64_MAX - 8);
    EXPECT(r.window_ms == UINT32_MAX && r.allowed_at_ms == UINT64_MAX);
    EXPECT(!energy_retry_ready(&r, UINT64_MAX - 1));
    EXPECT(energy_retry_ready(&r, UINT64_MAX));
    energy_retry_reset(&r);
    EXPECT(r.allowed_at_ms == 0 && r.window_ms == r.first_ms);
}


static void private_broker_addresses_pass(void)
{
    EXPECT(lab_broker_uri_valid("mqtt://10.0.0.2:1"));
    EXPECT(lab_broker_uri_valid("mqtt://172.16.0.2:1883"));
    EXPECT(lab_broker_uri_valid("mqtt://172.31.255.2:65535"));
    EXPECT(lab_broker_uri_valid("mqtt://192.168.2.2:1883"));
}


static void broker_parser_rejects_unsafe_forms(void)
{
    const char *bad[] = {NULL, "", "mqtt://8.8.8.8:1883", "mqtt://172.32.0.1:1883",
        "mqtt://172.15.0.1:1883", "mqtt://localhost:1883", "mqtts://10.0.0.1:8883",
        "mqtt://[fe80::1]:1883", "mqtt://me:pw@10.0.0.1:1883", "mqtt://10.0.0.1:1883/foo",
        "mqtt://10.0.0.1:0", "mqtt://10.0.0.1:65536", "mqtt://10.0.0.1:999999",
        "mqtt://10.0.256.1:1883", "mqtt://10.0..1:1883", "mqtt://10.0.0.1:",
        "mqtt://010.0.0.1:1883", "mqtt://10.00.0.1:1883", "mqtt://10.0.0.1:01883",
        "mqtt://10.0.0.1:1883?x=1", "mqtt://10.0.0.1", "mqtt://10.0.0.1: 1883",
        "mqtt://10.0.0.1:1883\n"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        EXPECT(!lab_broker_uri_valid(bad[i]));
    }
}


static void topic_is_bounded_and_deterministic(void)
{
    char topic[ENERGY_NODE_TOPIC_LENGTH];
    char id[ENERGY_NODE_ID_LENGTH + 1];
    const uint8_t mac[6] = {0x00, 0x01, 0x2a, 0xbb, 0xcc, 0xfe};
    EXPECT(lab_node_identity(id, sizeof id, mac));
    EXPECT(strcmp(id, "00012abbccfe") == 0);
    EXPECT(lab_telemetry_topic(topic, sizeof topic, id));
    EXPECT(strcmp(topic, "demo/energy/00012abbccfe/telemetry") == 0);
    EXPECT(!lab_telemetry_topic(topic, sizeof topic, "00012a+bc#fe"));
    EXPECT(!lab_telemetry_topic(topic, 1, id));
    EXPECT(!lab_node_identity(id, 1, mac));
}


static void long_offline_period_drains_fifo_in_order(void)
{
    energy_node_t n; fake_broker_t b = {.result = 5};
    energy_node_init(&n, 1, 0);
    for (uint64_t i = 0; i < 40; ++i) {
        bool enqueued = energy_node_capture(&n, i * ENERGY_SAMPLE_PERIOD_MS, energy_synthetic_read, NULL);
        EXPECT(enqueued == (i < ENERGY_QUEUE_CAPACITY));
    }
    EXPECT(n.count == ENERGY_QUEUE_CAPACITY && n.dropped == 8);
    energy_node_broker(&n, true);
    for (uint64_t i = 1; i <= ENERGY_QUEUE_CAPACITY; ++i) {
        EXPECT(n.queue[n.front].sequence == i);
        EXPECT(energy_node_send(&n, 40 * ENERGY_SAMPLE_PERIOD_MS, publish_fake, &b));
        EXPECT(energy_node_ack(&n, b.result));
    }
    EXPECT(n.count == 0 && n.acknowledged == ENERGY_QUEUE_CAPACITY);
    EXPECT(energy_node_capture(&n, 40 * ENERGY_SAMPLE_PERIOD_MS, energy_synthetic_read, NULL));
    EXPECT(n.queue[n.front].sequence == 41);
}

static void meter_source_is_not_mislabeled(void)
{
    energy_node_t n; fake_broker_t b = {.result = 9};
    energy_reading_t r = {.power_w = 800, .voltage_mv = 230000, .source = ENERGY_METER};
    energy_node_init(&n, 1, 0);
    energy_node_broker(&n, true);
    EXPECT(energy_node_capture(&n, 0, given_reading, &r));
    EXPECT(energy_node_send(&n, 0, publish_fake, &b));
    EXPECT(strstr(b.payload, "\"source\":\"meter\"") != NULL);
    r.source = (energy_source_t)42;
    EXPECT(!energy_node_capture(&n, 5000, given_reading, &r));
    EXPECT(n.sensor_failures == 1 && n.count == 1);
}
static void custom_period_preserves_sequence_gaps(void)
{
    energy_node_t n;
    energy_node_init_period(&n, 1, 7, 2500);
    EXPECT(energy_node_capture(&n, 7, energy_synthetic_read, NULL));
    EXPECT(!energy_node_capture(&n, 2506, energy_synthetic_read, NULL));
    EXPECT(energy_node_capture(&n, 7508, energy_synthetic_read, NULL));
    EXPECT(n.missed_periods == 2 && n.queue[1].sequence == 4);
    EXPECT(n.next_sample_ms == 10007);
    energy_node_init_period(&n, 1, 0, 0);
    EXPECT(n.sample_period_ms == ENERGY_SAMPLE_PERIOD_MS);
}
/* tests */

int main(void)
{
    puts("TAP version 13");
    RUN(fresh_node_is_offline_and_empty);
    RUN(no_publish_without_transport);
    RUN(sampling_follows_configured_cadence);
    RUN(skipped_slots_remain_visible);
    RUN(offline_overflow_drops_newest);
    RUN(ring_wrap_keeps_sequence_order);
    RUN(head_remains_until_matching_puback);
    RUN(duplicate_ack_cannot_remove_next_sample);
    RUN(reconnect_does_not_duplicate_outbox_enqueue);
    RUN(outbox_expiration_replays_identical_payload);
    RUN(late_puback_can_complete_owned_sample);
    RUN(publish_rejection_uses_capped_backoff);
    RUN(accepted_publish_resets_backoff);
    RUN(unavailable_meter_reading_is_not_fabricated);
    RUN(meter_reading_limits);
    RUN(wire_payload_has_stable_names_and_types);
    RUN(wire_payload_reports_a_small_buffer);
    RUN(retry_deadline_saturates);
    RUN(private_broker_addresses_pass);
    RUN(broker_parser_rejects_unsafe_forms);
    RUN(topic_is_bounded_and_deterministic);
    RUN(long_offline_period_drains_fifo_in_order);
    RUN(meter_source_is_not_mislabeled);
    RUN(custom_period_preserves_sequence_gaps);
    /* registry */
    printf("1..%u\n", tests_passed);
    return EXIT_SUCCESS;
}
