# Fault matrix and observed evidence

| Scenario | Expected behavior | Where to check |
| --- | --- | --- |
| Broker unavailable at startup | Sample to the FIFO offline; no application publish call until transport is ready. | Host tests for controller behavior; hardware lab for Wi-Fi and actual MQTT. |
| Disconnect after enqueue | One in-flight packet remains owned by ESP-MQTT until PUBACK or expiry; do not enqueue a duplicate copy merely on reconnect. | Host tests simulate callbacks; validate the actual broker trace on the bench. |
| Duplicate or unexpected ACK | Reject mismatched IDs. Already-acknowledged IDs cannot dequeue the next reading in the absence of a matching owned packet. | Host C tests. |
| MQTT outbox expires | Keep reading, allocate a new packet ID on retry, and keep its wire payload byte-for-byte identical. | Host C tests with simulated expiry; check ESP-IDF configuration on target. |
| Sampling task stalls | Keep phase; expose missed slots as gaps and increment the missed counter. | Host C tests. |
| FIFO fills | Preserve the oldest queued readings, drop new ones, and count drops. | Host C tests and `make demo`. |
| Sensor says data unavailable | Avoid inventing a value; count a sensor failure and leave a sequence gap. | Host C tests with replacement adapter. |
| Port or address malformed | Fail Wi-Fi/MQTT bring-up before contacting a network. | Host URI parser tests; target config check. |
| Board resets | Lose volatile data; start a new attempt with a new boot discriminator. | Manual target lab only. |

Host tests exercise the state machine using a simulated time and transport.
They are not claims about RF behavior, power, latency, interoperability or
recovery timing on physical hardware. After passing the on-target matrix,
record SDK version, board revision, broker version, test duration, and the
observed sequence/counter deltas. Keep real credentials and identifiers private.
