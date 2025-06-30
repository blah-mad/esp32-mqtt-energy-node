# ESP32 and local MQTT broker lab

## Equipment

- An ESP32 development board with a serial link and a known-good USB data cable.
- A dedicated private 2.4 GHz WPA2 network that can reach your broker host.
- [ESP-IDF 5.4.1](https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32/get-started/index.html)
  and a local Mosquitto broker and client tools.

No voltage input or meter is connected. Do not connect this board directly
to mains electricity. The lab carries only synthetic readings.

## Broker and subscriber

Bind the broker to the private address on your isolated lab interface. Copy
`lab/mosquitto.conf.example` outside the repo and replace `192.168.1.50` if
needed. Protect the listener with a host firewall and do not forward it to the
internet. Anonymous plaintext transport is only for this controlled demo.

```sh
mosquitto -c /path/to/lab-mosquitto.conf -v
```

In another terminal (same isolated network):

```sh
mosquitto_sub -h 192.168.1.50 -p 1883 -t 'demo/energy/+/telemetry' -q 1 -v
```

## Build, flash, observe

Run these from the repository after sourcing the installed ESP-IDF environment:

```sh
idf.py set-target esp32
idf.py menuconfig
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Substitute the port for your board, such as `/dev/cu.usbserial-*` on macOS.
In **Energy Node Demo**, set the lab SSID, password, and
`mqtt://<private-ipv4>:<port>`, with explicit decimal IPv4 and port. The
sampling interval is optional (default 5000 ms). The board exits early if these
settings are missing or invalid. There is no cloud service or public broker.

Do not publish local `sdkconfig`, serial logs with device IDs, or configured
binaries: Wi-Fi settings are stored as compile-time strings. The CI build uses
empty lab settings, deliberately. Use an external provisioning design, broker
credentials, and TLS for any deployment beyond this isolated lab.

## Expected serial and subscriber behavior

- Observe `MQTT connected` and the exact topic in the serial monitor.
- The subscriber receives versioned JSON with `source: synthetic` roughly
  every five seconds under default settings. Counter logs appear every 30
  seconds.
- Stop the broker for 30 seconds, keeping the board powered. Restart the broker
  and reattach the subscriber. Look for catch-up readings by `seq`; this is
  a manual hardware test, not proof of lossless subscriber delivery. A
  subscriber attached late can miss non-retained backlog packets.
- For a better fault test, briefly disable the board's network while keeping
  the broker and subscriber connected; then restore the board's network.
  Inspect old sequences first, followed by fresh readings. Compare against
  the device's `acked`, `dropped`, `missed` and `read_failed` counters.
- Power-cycle the board during an outage to verify the documented RAM loss.
  Startup sequence and counters restart, and a new boot ID is expected.
