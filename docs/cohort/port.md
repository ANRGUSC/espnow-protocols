# C cohort portability and evidence

Run all or one of the pinned PyWiSim fixture files using Python 3.10 or later
and a C99 compiler.

~~~sh
python3 host_sim/cohort_check.py --output /tmp/cohort-replay
python3 host_sim/cohort_check.py --only beacon-etx --output /tmp/beacon-replay
~~~

The cohort pins 15 JSON files by source revision and SHA-256. Hashes are
checked before replay. Each simulated node has independent state. The host
runner calls the production transition and compares its ordered actions and
final observations against fixture expectations, including loss and duplicates.

The ESP32-C3 entry points route actual timer and receive callbacks through the
same functions. The numbered folders contain generated starter configurations
and handwritten transition implementations shared through the cohort component.
The deterministic host schedules prescribe delivery and are not measurements of
radio behavior. Firmware queue or timer admission failures can omit events. The
timer adapter caps its outstanding requests at 24. The existing wisim node table
assigns device roles. Wake state, clock inputs, encounters, logical slots, and FIFO
delivery are explicit simulation or adapter inputs where the examples need them.
Host conformance, firmware compilation, and physical board runs are separate checks.

Octet array frames carry raw protocol bytes. The demo adapter serializes normalized
record frames as tagged compact JSON and rejects oversized payloads. G-counter
uses a compact binary summary for its full declared roster. Wire representation
alone does not authenticate the sender.

cJSON 1.7.19 is vendored from upstream commit
c859b25da02955fef659d658b8f324b5cde87be3. Its MIT license is in the vendor
directory. It supplies parsing and values. The cohort owns protocol decisions
and fixture assertions.
