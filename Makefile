# Host build and tests. On QNX: make CC="qcc -Vgcc_ntox86_64"
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

all: $(BUILD)/test_hos

$(BUILD)/test_hos: tests/test_hos.c src/hos/hos.c src/hos/hos.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/test_hos.c src/hos/hos.c

$(BUILD):
	mkdir -p $@

test: $(BUILD)/test_hos
	./$(BUILD)/test_hos

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
