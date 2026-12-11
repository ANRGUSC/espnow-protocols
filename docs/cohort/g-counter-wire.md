# G-counter board wire format

The host fixtures use the normalized summary object. The ESP-NOW adapter
encodes that summary as a fixed-width frame so a fully populated vector
fits the 240-byte wisim payload budget.

| Offset | Field | Encoding |
| --- | --- | --- |
| 0 | Summary tag | 0xFD |
| 1–2 | Group | Unsigned 16-bit little-endian |
| 3 | Component count | Unsigned byte, 1–26 |
| 4 onward | Components | One unsigned 32-bit little-endian word per configured replica |

Components follow the fixed alphabetically ordered replica roster. The
sender identity is supplied by the adapter. The frame length must equal
four bytes plus four bytes per component, at most 108 bytes. The decoder
checks the tag, count and exact length before reading components. The
transition still checks the group, configured roster length, remote
sender identity and component owned by this node. Matching roster
configuration and authentic summaries are assumptions.

The byte-level golden test is independent of the normalized fixture
replay. Run it from the repository root.

```sh
cc -std=c99 -Wall -Wextra -Werror \
  -Icomponents/cohort/include -Icomponents/cohort/vendor/cjson \
  host_sim/cohort_g_counter_wire.c components/cohort/protocols/g_counter.c \
  components/cohort/values.c components/cohort/vendor/cjson/cJSON.c \
  -lm -o /tmp/cohort-g-counter-wire
/tmp/cohort-g-counter-wire
```
