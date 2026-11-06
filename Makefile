# Host build and tests. On QNX: make CC="qcc -Vgcc_ntox86_64"
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

HOS := src/hos/hos.c src/hos/hos.h
DUTYLOG := src/dutylog/dutylog.c src/dutylog/dutylog.h src/dutylog/sha256.c src/dutylog/sha256.h
TESTS := $(BUILD)/test_hos $(BUILD)/test_dutylog

all: $(TESTS)

$(BUILD)/test_hos: tests/test_hos.c $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_dutylog: tests/test_dutylog.c $(DUTYLOG) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD):
	mkdir -p $@

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
