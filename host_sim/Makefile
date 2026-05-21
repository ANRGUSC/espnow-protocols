# host_sim — compile every example with stubbed wisim/esp APIs to catch
# C errors without needing the ESP-IDF toolchain. This is a syntax check,
# not a functional simulator. See wisim_host.c.

EXAMPLES := 00_hello 01_flooding 02_echo 03_aodv 04_consensus \
            05_leader_election 06_two_phase_commit

CFLAGS := -std=c99 -Wall -Wextra -Wno-unused-parameter -fsyntax-only \
          -I../components/wisim/include -Istubs

.PHONY: check clean
check:
	@pass=0; fail=0; \
	for ex in $(EXAMPLES); do \
	  printf '  CHECK %-22s ' $$ex; \
	  if gcc $(CFLAGS) ../examples/$$ex/main/main.c 2>err.log; then \
	    echo PASS; pass=$$((pass+1)); \
	  else \
	    echo FAIL; cat err.log; fail=$$((fail+1)); \
	  fi; \
	done; \
	rm -f err.log; \
	echo; echo "Result: $$pass passed, $$fail failed."; \
	test $$fail -eq 0

clean:
	rm -f *.o err.log
