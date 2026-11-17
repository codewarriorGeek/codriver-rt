# Host build and tests. On QNX: make CC="qcc -Vgcc_ntox86_64"
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

HOS := src/hos/hos.c src/hos/hos.h
DUTYLOG := src/dutylog/dutylog.c src/dutylog/dutylog.h src/dutylog/sha256.c src/dutylog/sha256.h
VBUS := src/vbus/j1939.c src/vbus/j1939.h
AUDIO := src/audio/pcm_wire.c src/audio/pcm_wire.h
TESTS := $(BUILD)/test_hos $(BUILD)/test_dutylog $(BUILD)/test_j1939 $(BUILD)/test_pcm_wire

# QNX keeps sockets in libsocket: make vbusdump CC="qcc -Vgcc_ntox86_64" NETLIBS=-lsocket
NETLIBS ?=

all: $(TESTS) $(BUILD)/vbusdump $(BUILD)/sayout

$(BUILD)/vbusdump: src/vbus/vbusdump.c $(VBUS) $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS)

vbusdump: $(BUILD)/vbusdump

$(BUILD)/sayout: src/audio/sayout.c $(AUDIO) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS)

sayout: $(BUILD)/sayout

$(BUILD)/test_hos: tests/test_hos.c $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_dutylog: tests/test_dutylog.c $(DUTYLOG) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_j1939: tests/test_j1939.c $(VBUS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD)/test_pcm_wire: tests/test_pcm_wire.c $(AUDIO) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD):
	mkdir -p $@

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done
	@echo "== tests/test_drivesim.py"; python3 tests/test_drivesim.py

clean:
	rm -rf $(BUILD)

.PHONY: all test clean vbusdump sayout
