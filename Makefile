# Host build and tests. On QNX: make CC="qcc -Vgcc_ntox86_64"
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

HOS := src/hos/hos.c src/hos/hos.h
DUTYLOG := src/dutylog/dutylog.c src/dutylog/dutylog.h src/dutylog/sha256.c src/dutylog/sha256.h
VBUS := src/vbus/j1939.c src/vbus/j1939.h
AUDIO := src/audio/pcm_wire.c src/audio/pcm_wire.h
VOICED := src/voiced/wake.c src/voiced/wake.h src/voiced/endpoint.c src/voiced/endpoint.h
TESTS := $(BUILD)/test_hos $(BUILD)/test_dutylog $(BUILD)/test_j1939 $(BUILD)/test_pcm_wire \
         $(BUILD)/test_voiced

# QNX keeps sockets in libsocket: make vbusdump CC="qcc -Vgcc_ntox86_64" NETLIBS=-lsocket
NETLIBS ?=

all: $(TESTS) $(BUILD)/vbusdump $(BUILD)/sayout

$(BUILD)/vbusdump: src/vbus/vbusdump.c $(VBUS) $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS)

vbusdump: $(BUILD)/vbusdump

$(BUILD)/sayout: src/audio/sayout.c $(AUDIO) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS)

sayout: $(BUILD)/sayout

# voiced links the QNX build of whisper.cpp (Parakeet ASR + Silero VAD):
#   make voiced CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket
WHISPER ?= $(HOME)/qnx/whisper/src
WBUILD ?= $(WHISPER)/build-qnx
WLIBS := $(WBUILD)/src/libparakeet.a $(WBUILD)/src/libwhisper.a $(WBUILD)/ggml/src/libggml.a \
         $(WBUILD)/ggml/src/libggml-cpu.a $(WBUILD)/ggml/src/libggml-base.a
VOICED_O := $(BUILD)/wake.o $(BUILD)/endpoint.o $(BUILD)/pcm_wire.o

$(BUILD)/%.o: src/voiced/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/pcm_wire.o: src/audio/pcm_wire.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/voiced: src/voiced/voiced.cpp $(VOICED_O) $(VOICED) $(AUDIO) | $(BUILD)
	$(CXX) -std=gnu++17 -O2 -Wall -Wextra -Werror -DGGML_USE_CPU -I$(WHISPER)/include \
	  -I$(WHISPER)/ggml/include -o $@ src/voiced/voiced.cpp $(VOICED_O) $(WLIBS) $(NETLIBS) -lm

voiced: $(BUILD)/voiced

$(BUILD)/test_hos: tests/test_hos.c $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_dutylog: tests/test_dutylog.c $(DUTYLOG) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_j1939: tests/test_j1939.c $(VBUS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD)/test_pcm_wire: tests/test_pcm_wire.c $(AUDIO) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_voiced: tests/test_voiced.c $(VOICED) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD):
	mkdir -p $@

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done
	@echo "== tests/test_drivesim.py"; python3 tests/test_drivesim.py

clean:
	rm -rf $(BUILD)

.PHONY: all test clean vbusdump sayout voiced
