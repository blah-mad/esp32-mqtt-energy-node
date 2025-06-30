# Verification status

- Native C: verified on Apple Silicon with Apple Clang, C11, and strict
  warning flags. All 24 host cases passed.
- UndefinedBehaviorSanitizer: all 24 passed, with no sanitizer diagnostics.
- AddressSanitizer: the macOS host process did not produce a result and was
  stopped. The Linux CI workflow is configured to exercise the combined
  address/undefined sanitizers; it has not run on GitHub yet.
- Host outage demonstration: 32 JSON records in order, and eight dropped
  samples reported after the simulated outage. This uses a fake broker and a
  deterministic clock.
- ESP32 cross-build: configured for ESP-IDF 5.4.1; not verified locally.
  SDK downloads failed before installation on the review machine. The
  separate firmware build workflow does not flash or use Wi-Fi credentials.
- Physical hardware, Wi-Fi, and live MQTT: not tested. Use the
  [board and broker checks](LAB.md) to record actual device behavior before
  claiming a hardware demonstration.
