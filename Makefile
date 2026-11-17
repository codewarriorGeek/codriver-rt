# Host build and tests. On QNX: make CC="qcc -Vgcc_ntox86_64"
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

HOS := src/hos/hos.c src/hos/hos.h
DUTYLOG := src/dutylog/dutylog.c src/dutylog/dutylog.h src/dutylog/sha256.c src/dutylog/sha256.h
VBUS := src/vbus/j1939.c src/vbus/j1939.h
TESTS := $(BUILD)/test_hos $(BUILD)/test_dutylog $(BUILD)/test_j1939

# QNX keeps sockets in libsocket: make vbusdump CC="qcc -Vgcc_ntox86_64" NETLIBS=-lsocket
NETLIBS ?=

all: $(TESTS) $(BUILD)/vbusdump

$(BUILD)/vbusdump: src/vbus/vbusdump.c $(VBUS) $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS)

vbusdump: $(BUILD)/vbusdump

$(BUILD)/test_hos: tests/test_hos.c $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_dutylog: tests/test_dutylog.c $(DUTYLOG) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_j1939: tests/test_j1939.c $(VBUS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD):
	mkdir -p $@

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done
	@echo "== tests/test_drivesim.py"; python3 tests/test_drivesim.py

clean:
	rm -rf $(BUILD)

.PHONY: all test clean vbusdump
