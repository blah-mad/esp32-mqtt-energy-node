# ESP32 MQTT Energy Node

[![C11](https://img.shields.io/badge/C-C11-informational)](#run-it-without-an-esp32)
[![ESP-IDF 5.4.1](https://img.shields.io/badge/ESP--IDF-5.4.1-informational)](#build-for-esp32-with-esp-idf)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

A standalone ESP32 firmware example that publishes simulated energy meter
readings over MQTT, built around a small, portable Embedded C telemetry state
machine:

- a bounded offline FIFO queue that survives outages without unbounded memory,
- capped exponential backoff for Wi-Fi reassociation,
- QoS 1 delivery with one publish in flight and PUBACK-driven retries,
- a single owner task for event ordering, and
- native fault-injection tests that run without hardware.

No employer code or data, physical meter, cloud account, or backend service is
required, and the host demo never touches the network.

## Quick start (no ESP32 needed)

You need a C11 compiler and Make on macOS or Linux:

```sh
git clone https://github.com/blah-mad/esp32-mqtt-energy-node.git
cd esp32-mqtt-energy-node
make test          # strict C warnings; deterministic native tests
make demo          # simulate a 200-second outage, then emit JSON lines
make ubsan         # UndefinedBehaviorSanitizer
make sanitize      # combined address and undefined sanitizers where supported
```

`make demo` samples 40 times while offline, retains the first 32 readings, and
prints them as JSON Lines. The simulated broker acknowledges each accepted
record, and the stderr summary reports 32 acknowledgments and eight drops.

## Build for ESP32

Targets ESP-IDF 5.4.1 on the original `esp32` target:

```sh
idf.py set-target esp32
idf.py menuconfig   # Energy Node Demo settings; keep sdkconfig private
idf.py build
```

Put the broker on an isolated private IPv4 lab network, then follow the
[board and Mosquitto lab](docs/LAB.md) to configure, flash, subscribe, and
deliberately interrupt the connection. Do not use this unencrypted lab setup on
a shared or internet-facing network.

## Why the queue works this way

- **Bounded and honest.** A 32-reading FIFO in RAM preserves older unsent
  samples. When it fills, the newest reading is dropped and counted. There is
  no flash logging and no persistence across resets.
- **One publish in flight.** The head stays queued until its matching PUBACK.
  On expiry the same reading is retried with stable identifiers, so downstream
  consumers should deduplicate QoS 1 deliveries.
- **One owner of ordering.** The firmware task owns event ordering; Wi-Fi and
  MQTT callbacks only enqueue events. Wi-Fi association retries back off
  exponentially with a cap, while the ESP-MQTT client handles broker reconnects
  separately.
- **Swap the source, keep the contract.** A meter callback can replace the
  synthetic generator without touching the queue or wire protocol. Failed or
  skipped reads produce sequence gaps instead of fabricated values.

## Documentation

| Document | What it covers |
| --- | --- |
| [Protocol](docs/PROTOCOL.md) | Wire format and delivery contract. |
| [Telemetry schema](schema/telemetry-v1.schema.json) | JSON Schema for v1 records. |
| [Adapter interface](docs/ADAPTER.md) | Replacing the synthetic source. |
| [Fault matrix](docs/FAULTS.md) | Injected faults and expected behavior. |
| [Verification](docs/VERIFICATION.md) | What has been checked, and how. |
| [Lab setup](docs/LAB.md) | Board, Mosquitto broker, and flashing. |

## Repository map

| Path | Responsibility |
| --- | --- |
| `main/energy.c` | Portable telemetry, clock/retry logic, queue and serialization. |
| `main/lab_mqtt.c` | Private IPv4 broker and bounded topic parsing. |
| `main/app_main.c` | ESP-IDF Wi-Fi, timers, MQTT, and FreeRTOS event handoff. |
| `test/test_main.c` | Native C host tests with simulated sources and transport. |
| `tools/offline_demo.c` | Deterministic host C outage simulation. |
| `lab/mosquitto.conf.example` | Isolated-lab broker configuration example. |

This is an engineering demo, not a production meter, and it makes no
hardware-tested deployment claim. The code in this repository is under the
[MIT License](LICENSE); ESP-IDF and Mosquitto are external dependencies under
their own terms.
