# Host build and tests. On QNX: make CC="qcc -Vgcc_ntox86_64"
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

HOS := src/hos/hos.c src/hos/hos.h
DUTYLOG := src/dutylog/dutylog.c src/dutylog/dutylog.h src/dutylog/sha256.c src/dutylog/sha256.h
VBUS := src/vbus/j1939.c src/vbus/j1939.h
AUDIO := src/audio/pcm_wire.c src/audio/pcm_wire.h
VOICED := src/voiced/wake.c src/voiced/wake.h src/voiced/endpoint.c src/voiced/endpoint.h \
          src/voiced/hpf.c src/voiced/hpf.h
SAFETY := src/vbus/vstate.c src/vbus/vstate.h src/guardian/hazard.c src/guardian/hazard.h \
          src/cabaudio/arbiter.c src/cabaudio/arbiter.h src/audio/wav.c src/audio/wav.h
TESTS := $(BUILD)/test_hos $(BUILD)/test_dutylog $(BUILD)/test_j1939 $(BUILD)/test_pcm_wire \
         $(BUILD)/test_voiced $(BUILD)/test_safety $(BUILD)/test_es_g2p $(BUILD)/test_factcheck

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
#   make BUILD=build-qnx voiced CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket
WHISPER ?= $(HOME)/qnx/whisper/src
WBUILD ?= $(WHISPER)/build-qnx
WLIBS := $(WBUILD)/src/libparakeet.a $(WBUILD)/src/libwhisper.a $(WBUILD)/ggml/src/libggml.a \
         $(WBUILD)/ggml/src/libggml-cpu.a $(WBUILD)/ggml/src/libggml-base.a
VOICED_O := $(BUILD)/wake.o $(BUILD)/endpoint.o $(BUILD)/hpf.o $(BUILD)/pcm_wire.o

$(BUILD)/%.o: src/voiced/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/pcm_wire.o: src/audio/pcm_wire.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/voiced: src/voiced/voiced.cpp $(VOICED_O) $(VOICED) $(AUDIO) | $(BUILD)
	$(CXX) -std=gnu++17 -O2 -Wall -Wextra -Werror -DGGML_USE_CPU -I$(WHISPER)/include \
	  -I$(WHISPER)/ggml/include -o $@ src/voiced/voiced.cpp $(VOICED_O) $(WLIBS) $(NETLIBS) -lm

voiced: $(BUILD)/voiced

# The safety path, QNX only (resource managers, pulses, timers):
#   make BUILD=build-qnx safety CC="qcc -Vgcc_ntox86_64" NETLIBS=-lsocket
QFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror

$(BUILD)/vbusd: src/vbus/vbusd.c src/vbus/vstate.c src/vbus/j1939.c src/hos/hos.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS) -lsecpol -lm

$(BUILD)/guardian: src/guardian/guardian.c src/guardian/hazard.c src/vbus/vstate.c src/vbus/j1939.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD)/cabaudio: src/cabaudio/cabaudio.c src/cabaudio/arbiter.c src/audio/wav.c src/audio/pcm_wire.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS)

$(BUILD)/cabctl: src/cabaudio/cabctl.c src/audio/wav.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $(filter %.c,$^)

safety: $(BUILD)/vbusd $(BUILD)/guardian $(BUILD)/cabaudio $(BUILD)/cabctl

# ttsd links Phonon's C interface (ptts-ffi), built for QNX from Rust: see ports/phonon/
PHONON ?= $(HOME)/qnx/rust/xn-ptts
PTTS_LIB := $(PHONON)/target/x86_64-pc-qnx/release/libptts_ffi.a

# and, for Spanish, sherpa-onnx's C API with a Piper voice (see the companion
# port, sherpa-onnx-qnx): static sherpa libraries, onnxruntime as a shared
# library, found on the target in /data/sherpa/lib (rpath).
SHERPA ?= $(HOME)/qnx/sherpa-onnx
SHERPA_BUILD ?= $(HOME)/qnx/sherpa-build
ORT_LIB ?= $(QNX_TARGET)/x86_64/usr/local/lib/libonnxruntime.so
SL := $(SHERPA_BUILD)/lib
SHERPA_LIBS := $(SL)/libsherpa-onnx-c-api.a $(SL)/libsherpa-onnx-core.a $(SL)/libutf8proc.a \
  $(SL)/libkaldi-hmm-gmm-core.a $(SL)/libkaldi-native-fbank-core.a $(SL)/libkissfft-float.a \
  $(SL)/libkaldi-decoder-core.a $(SL)/libsherpa-onnx-kaldifst-core.a \
  -Wl,--push-state,--whole-archive $(SL)/libfstlookahead.a $(SL)/libfstngram.a -Wl,--pop-state \
  $(SL)/libkaldi-native-io-core.a $(SL)/libssentencepiece_core.a $(ORT_LIB) \
  $(SL)/libsherpa-onnx-fstfar.a $(SL)/libsherpa-onnx-fst.a
TTSD_SRC := src/ttsd/ttsd.c src/ttsd/es_g2p.c src/ttsd/resample.c

$(BUILD)/ttsd: $(TTSD_SRC) src/ttsd/es_g2p.h src/ttsd/resample.h src/ipc/codriver_ipc.h $(PTTS_LIB) | $(BUILD)
	$(CC) $(QFLAGS) -I$(PHONON)/ptts-ffi/include -I$(SHERPA) -c -o $(BUILD)/ttsd.o src/ttsd/ttsd.c
	$(CC) $(QFLAGS) -c -o $(BUILD)/es_g2p.o src/ttsd/es_g2p.c
	$(CC) $(QFLAGS) -c -o $(BUILD)/resample.o src/ttsd/resample.c
	$(CXX) -o $@ $(BUILD)/ttsd.o $(BUILD)/es_g2p.o $(BUILD)/resample.o $(SHERPA_LIBS) $(PTTS_LIB) \
	  -Wl,--disable-new-dtags,-rpath,/data/sherpa/lib -lsocket -lregex -lfsnotify -lgcc_s -lc -lm

ttsd: $(BUILD)/ttsd

$(BUILD)/hosd: src/hos/hosd.c src/hos/hos.c src/dutylog/dutylog.c src/dutylog/sha256.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $(filter %.c,$^)

hosd: $(BUILD)/hosd

# brain links the QNX build of llama.cpp (see ports/llama.cpp and docs/G0-llm-on-qnx.md):
#   make BUILD=build-qnx brain CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket
LLAMA ?= $(HOME)/qnx/llama/llama.cpp-b9006
LBUILD ?= $(LLAMA)/build-qnx
LLIBS := $(LBUILD)/src/libllama.a $(LBUILD)/ggml/src/libggml.a $(LBUILD)/ggml/src/libggml-cpu.a \
         $(LBUILD)/ggml/src/libggml-base.a

$(BUILD)/brain_hos.o: src/hos/hos.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/brain: src/brain/brain.cpp src/brain/factcheck.hpp $(BUILD)/brain_hos.o src/ipc/codriver_ipc.h | $(BUILD)
	$(CXX) -std=gnu++17 -O2 -Wall -Wextra -Werror -I$(LLAMA)/include -I$(LLAMA)/ggml/include \
	  -o $@ src/brain/brain.cpp $(BUILD)/brain_hos.o $(LLIBS) $(NETLIBS) -lm

$(BUILD)/warden: src/warden/warden.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ src/warden/warden.c -lsecpol

warden: $(BUILD)/warden

$(BUILD)/hog: src/tools/hog.c | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $<

hog: $(BUILD)/hog

$(BUILD)/telemetryd: src/telemetry/telemetryd.c src/vbus/vstate.c src/vbus/j1939.c src/hos/hos.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ $(filter %.c,$^) $(NETLIBS) -lm

telemetryd: $(BUILD)/telemetryd

brain: $(BUILD)/brain $(BUILD)/ask

$(BUILD)/ask: src/brain/ask.c src/ipc/codriver_ipc.h | $(BUILD)
	$(CC) $(QFLAGS) -o $@ src/brain/ask.c

$(BUILD)/test_hos: tests/test_hos.c $(HOS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_dutylog: tests/test_dutylog.c $(DUTYLOG) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_j1939: tests/test_j1939.c $(VBUS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD)/test_pcm_wire: tests/test_pcm_wire.c $(AUDIO) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(BUILD)/test_voiced: tests/test_voiced.c $(VOICED) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD)/test_safety: tests/test_safety.c $(SAFETY) $(VBUS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

ES_G2P := src/ttsd/es_g2p.c src/ttsd/es_g2p.h src/ttsd/resample.c src/ttsd/resample.h

$(BUILD)/test_es_g2p: tests/test_es_g2p.c $(ES_G2P) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lm

$(BUILD)/test_factcheck: tests/test_factcheck.cpp src/brain/factcheck.hpp | $(BUILD)
	$(CXX) -std=gnu++17 -O2 -Wall -Wextra -Werror -o $@ tests/test_factcheck.cpp

$(BUILD):
	mkdir -p $@

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done
	@echo "== tests/test_drivesim.py"; python3 tests/test_drivesim.py

clean:
	rm -rf $(BUILD)

.PHONY: all test clean vbusdump sayout voiced safety ttsd hosd brain warden hog telemetryd
