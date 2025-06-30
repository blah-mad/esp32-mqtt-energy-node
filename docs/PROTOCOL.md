# Energy Node Demo telemetry contract

**Topic:** `demo/energy/<station-id>/telemetry`, where the station ID is the
12 lowercase hex digits of the lab board's station MAC. This is a stable
hardware identifier, not an anonymization mechanism. Do not share live traffic
from a production fleet under this topic scheme.

**MQTT:** QoS 1, retain false. Each JSON message describes a single reading.
There are no commands, subscriptions, control outputs, or actuation in the
firmware.

```json
{"schema":1,"source":"synthetic","boot_id":"0000002a","seq":1,"uptime_ms":0,"power_w":102,"voltage_mv":229125}
```

| Field | Meaning |
| --- | --- |
| `schema` | Payload version. This version is 1. |
| `source` | `synthetic` for the shipped generator; `meter` for a replacement adapter that supplies measured readings. |
| `boot_id` | Eight lowercase hexadecimal digits used to distinguish ordinary reboot lifetimes. It is not a security token or a collision-free identifier. |
| `seq` | Starts at 1 and advances for each scheduled slot, sending gaps when the device skips a period, rejects a reading, or drops the newest sample with a full FIFO. |
| `uptime_ms` | Observation time from the device's monotonic clock, not a UTC timestamp. |
| `power_w` | Whole watts, unsigned 16-bit. This schema does not express signed import/export power or cumulative energy. |
| `voltage_mv` | Whole millivolts, 0 to 1,000,000. Zero is valid. |

## State and delivery

```text
meter callback -> 32-reading RAM FIFO -> one ESP-MQTT outbox entry
                              ^                         |
                              +--- dequeue on PUBACK --+
```

- No PUBACK: keep the oldest reading in the FIFO. ESP-MQTT owns normal
  retransmission for the single accepted packet across reconnections.
- Outbox expiry: release the packet ID but keep the reading, and enqueue the
  same payload again after backoff. A PUBACK from a previously expired packet
  cannot dequeue a newer packet with a different ID.
- Healthy reconnect: drain retained readings oldest first. New samples are
  dropped once the queue is full until there is room again. At 5 seconds per
  reading, the default queue holds 32 readings, or approximately 160 seconds
  of sampling capacity.
- Consumers should deduplicate using station ID from the topic plus boot ID
  and sequence. PUBACK acknowledges the broker, not downstream persistence.
  The FIFO is volatile; a reset loses all unacknowledged readings and resets
  counters. There is no lossless or exactly-once guarantee.
- An event-queue overflow is a visible fatal error. Resetting loses volatile
  data, but avoids silently treating an unobserved PUBACK as delivery.

For a larger system, add durable local storage, per-device credentials and
TLS, a durable boot lineage ID, and application-level ingestion receipts.
