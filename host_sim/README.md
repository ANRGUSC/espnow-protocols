# host_sim

A lightweight compile-check that runs without the ESP-IDF toolchain.

```sh
make check
```

Compiles every `examples/*/main/main.c` against stub versions of `wisim.h`
and `esp_random.h`. Pass = the example is syntactically valid C using the
wisim API correctly. **It does not exercise protocol behavior.**

A multi-node behavioral simulator would need separate processes (the
examples use file-scope `static` state, which would be shared across
virtual nodes in a single process). Out of scope for now — verify
protocol behavior on real boards.
