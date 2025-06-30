# Replacing the synthetic sensor

The sample boundary is a single C callback called from the application's one
owner task:

```c
bool meter_read(void *context, uint64_t sequence, energy_reading_t *reading);
```

Return `true` and fill integer watts, millivolts, and `ENERGY_METER` only when
you have an actual valid reading. Return `false` on timeout or when the driver
has no fresh value. Zero watts or volts is not an error. Return quickly; if the
physical device needs slow polling, have a separate driver task feed its latest
validated reading to the sampling task via a small queue. Do not mutate
`energy_node_t` from a driver, interrupt, or MQTT callback.

For example, use an isolated external meter that already exposes digital
measurements, or a host-simulated adapter for development. Board-specific meter
drivers, electrical validation, calibration, and mains safety are outside this
demo. Plug adapter tests into the host suite before replacing the callback in
`main/app_main.c`.

The core can also be ported off ESP32: provide a C11 monotonic clock, a sensor
callback, and a transport that copies payload bytes into its own outbox and
returns a positive message ID or a failure. Feed matching ACK and expiration
events back from that same serial owner context. See `main/energy.h` and
`test/test_main.c`; none of that core C depends on ESP-IDF.
