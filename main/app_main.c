/* SPDX-License-Identifier: MIT */
#include "energy.h"
#include "lab_mqtt.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "mqtt_client.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#if !CONFIG_MQTT_REPORT_DELETED_MESSAGES
#error "Enable CONFIG_MQTT_REPORT_DELETED_MESSAGES to recover expired QoS 1 messages"
#endif

typedef enum {
    NODE_WIFI_STARTED, NODE_WIFI_DOWN, NODE_GOT_IP, NODE_LOST_IP,
    NODE_MQTT_UP, NODE_MQTT_DOWN, NODE_MQTT_ACK, NODE_MQTT_EXPIRE,
} node_event_kind_t;

typedef struct {
    node_event_kind_t kind;
    int message_id;
} node_event_t;

static const char *const TAG = "energy_node";
static QueueHandle_t queue;
static atomic_bool event_overflow;
static energy_node_t telemetry;
static energy_retry_t wifi_retry;
static esp_mqtt_client_handle_t mqtt;
static bool ip_ready;
static bool mqtt_link_up;
static bool wifi_connect_pending;
static bool wifi_enabled;
static bool mqtt_started;
static char mqtt_id[ENERGY_NODE_ID_LENGTH + 1u];
static char topic[ENERGY_NODE_TOPIC_LENGTH];

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000u;
}

static void post(node_event_kind_t kind, int message_id)
{
    const node_event_t event = {.kind = kind, .message_id = message_id};
    /* Never hold the MQTT task in a queue wait while it owns its internal lock. */
    if (xQueueSend(queue, &event, 0) != pdPASS) {
        atomic_store(&event_overflow, true);
    }
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        post(NODE_WIFI_STARTED, 0);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        post(NODE_WIFI_DOWN, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        post(NODE_GOT_IP, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        post(NODE_LOST_IP, 0);
    }
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    const esp_mqtt_event_handle_t event = data;
    switch (id) {
    case MQTT_EVENT_CONNECTED: post(NODE_MQTT_UP, 0); break;
    case MQTT_EVENT_DISCONNECTED: post(NODE_MQTT_DOWN, 0); break;
    case MQTT_EVENT_PUBLISHED: post(NODE_MQTT_ACK, event->msg_id); break;
    case MQTT_EVENT_DELETED: post(NODE_MQTT_EXPIRE, event->msg_id); break;
    default: break;
    }
}

static int publish(void *context, const char *payload, size_t length)
{
    return esp_mqtt_client_enqueue((esp_mqtt_client_handle_t)context, topic,
                                   payload, (int)length, 1, 0, true);
}

static void handle_event(node_event_t event, uint64_t now)
{
    switch (event.kind) {
    case NODE_WIFI_STARTED:
        wifi_enabled = true;
        break;
    case NODE_WIFI_DOWN:
        if (wifi_connect_pending || ip_ready) {
            energy_retry_defer(&wifi_retry, now);
        }
        wifi_connect_pending = false;
        ip_ready = false;
        energy_node_broker(&telemetry, false);
        break;
    case NODE_GOT_IP:
        ip_ready = true;
        energy_node_broker(&telemetry, mqtt_link_up);
        wifi_connect_pending = false;
        energy_retry_reset(&wifi_retry);
        if (!mqtt_started) {
            ESP_ERROR_CHECK(esp_mqtt_client_start(mqtt));
            mqtt_started = true;
        }
        break;
    case NODE_LOST_IP:
        /* DHCP can recover on its own when the station is still associated. */
        ip_ready = false;
        energy_node_broker(&telemetry, false);
        break;
    case NODE_MQTT_UP:
        mqtt_link_up = true;
        energy_node_broker(&telemetry, ip_ready);
        ESP_LOGI(TAG, "MQTT connected. Topic: %s", topic);
        break;
    case NODE_MQTT_DOWN:
        mqtt_link_up = false;
        energy_node_broker(&telemetry, false);
        break;
    case NODE_MQTT_ACK:
        (void)energy_node_ack(&telemetry, event.message_id);
        break;
    case NODE_MQTT_EXPIRE:
        (void)energy_node_expire(&telemetry, event.message_id, now);
        break;
    }
}

static void wifi_start(void)
{
    ESP_ERROR_CHECK(nvs_flash_init()); /* Never erase a flash partition automatically. */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    if (!esp_netif_create_default_wifi_sta()) {
        abort();
    }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    wifi_config_t wifi = {0};
    /* Lengths were validated before copying. Zero-filled start gives termination. */
    memcpy(wifi.sta.ssid, CONFIG_ENERGY_WIFI_SSID, sizeof CONFIG_ENERGY_WIFI_SSID - 1u);
    memcpy(wifi.sta.password, CONFIG_ENERGY_WIFI_PASSWORD, sizeof CONFIG_ENERGY_WIFI_PASSWORD - 1u);
    wifi.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void app_main(void)
{
    if (sizeof CONFIG_ENERGY_WIFI_SSID < 2u || sizeof CONFIG_ENERGY_WIFI_SSID > 32u ||
        sizeof CONFIG_ENERGY_WIFI_PASSWORD < 9u || sizeof CONFIG_ENERGY_WIFI_PASSWORD > 64u ||
        !lab_broker_uri_valid(CONFIG_ENERGY_MQTT_URI)) {
        ESP_LOGE(TAG, "Set lab SSID (1-31 bytes), WPA2 password (8-63 bytes), and private broker URI in menuconfig.");
        return;
    }
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
    if (!lab_node_identity(mqtt_id, sizeof mqtt_id, mac) ||
        !lab_telemetry_topic(topic, sizeof topic, mqtt_id)) {
        abort();
    }
    const esp_mqtt_client_config_t mqtt_config = {
        .broker.address.uri = CONFIG_ENERGY_MQTT_URI,
        .credentials.client_id = mqtt_id,
        .network.reconnect_timeout_ms = 3000,
        .network.timeout_ms = 3000,
        .session.keepalive = 15,
        .outbox.limit = 2048,
    };
    queue = xQueueCreate(24, sizeof(node_event_t));
    mqtt = esp_mqtt_client_init(&mqtt_config);
    if (!queue || !mqtt) {
        abort();
    }
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(mqtt, ESP_EVENT_ANY_ID, mqtt_event, NULL));
    energy_node_init_period(&telemetry, esp_random(), now_ms(), CONFIG_ENERGY_SAMPLE_INTERVAL_MS);
    energy_retry_init(&wifi_retry, 1000, 30000);
    wifi_start();

    uint64_t next_report_ms = now_ms() + 30000u;
    uint64_t wifi_attempt_deadline_ms = 0;
    for (;;) {
        node_event_t event;
        if (xQueueReceive(queue, &event, pdMS_TO_TICKS(100)) == pdPASS) {
            handle_event(event, now_ms());
        }

        if (atomic_load(&event_overflow)) {
            /* Dropping a PUBACK would stall the FIFO. Fail visibly instead. */
            ESP_LOGE(TAG, "Event queue overflow; resetting rather than guessing delivery state.");
            abort();
        }
        const uint64_t now = now_ms();
        if (wifi_connect_pending && now >= wifi_attempt_deadline_ms) {
            wifi_connect_pending = false;
            (void)esp_wifi_disconnect();
            energy_retry_defer(&wifi_retry, now);
        }
        if (wifi_enabled && !ip_ready && !wifi_connect_pending &&
            energy_retry_ready(&wifi_retry, now)) {
            if (esp_wifi_connect() == ESP_OK) {
                wifi_connect_pending = true;
                wifi_attempt_deadline_ms = now + 20000u;
            } else {
                energy_retry_defer(&wifi_retry, now);
            }
        }
        (void)energy_node_capture(&telemetry, now, energy_synthetic_read, NULL);
        (void)energy_node_send(&telemetry, now, publish, mqtt);
        if (now >= next_report_ms) {
            ESP_LOGI(TAG, "queued=%u acked=%" PRIu64 " dropped=%" PRIu64
                     " missed=%" PRIu64 " read_failed=%" PRIu64,
                     (unsigned)telemetry.count, telemetry.acknowledged,
                     telemetry.dropped, telemetry.missed_periods, telemetry.sensor_failures);
            next_report_ms = now + 30000u;
        }
    }
}
