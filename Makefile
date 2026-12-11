SDK ?= $(PS5_PAYLOAD_SDK)
ifeq ($(SDK),)
SDK := /opt/ps5-payload-sdk
endif
CC := $(SDK)/bin/prospero-clang
CFLAGS := -target x86_64-sie-ps5 -O2 -Wall -Wextra -Wno-unused-parameter -DWAVE_UNIFIED
OUT := release/gta-my-wave-1.0.0.elf
DEPS ?= $(CURDIR)/.deps/install
OPENSSL ?= $(PS5_OPENSSL)
WAVE_SRC := src/player/wave.c src/player/wave_log.c src/third_party/cJSON.c
WAVE_LIBS := $(DEPS)/lib/libcurl.a $(OPENSSL)/lib/libssl.a $(OPENSSL)/lib/libcrypto.a
.DEFAULT_GOAL := all
.PHONY: all check
all: $(OUT)

# 1. Build overlay ELF (injected into SceShellUI for Now Playing display)
src/svc/shellui_overlay.elf: src/svc/shellui_overlay.c src/svc/shellui_overlay.h
	$(CC) $(CFLAGS) -fPIC -nostartfiles -Wl,-e,_start \
		-o $@ $< -lkernel_sys -lmonosgen-2.0

# 2. Build radio service ELF (speaker output + overlay)
src/svc/radio_svc.elf: src/svc/radio_svc.c src/svc/shellui_inject.c src/svc/overlay_elf.S src/svc/shellui_overlay.elf
	cd src/svc && $(CC) $(CFLAGS) -o radio_svc.elf \
		radio_svc.c shellui_inject.c overlay_elf.S \
		-lkernel_sys -lpthread

# 3. Build main radio player ELF (embeds the service ELF)
src/player/wave_assets.h: assets/index.html assets/cacert.pem scripts/embed_assets.py
	python3 scripts/embed_assets.py

$(OUT): src/player/wave_config.h $(WAVE_LIBS) src/player/wave.h src/player/wave_log.h $(WAVE_SRC) src/player/wave_assets.h src/player/radio.c src/player/decoders.c src/player/stream.c src/player/game.c \
        src/player/gpu_overlay.c src/player/cover_art.c \
        src/svc/svc_inject.c src/svc/radio_svc.elf
	$(CC) $(CFLAGS) \
		-Isrc/player -Isrc/svc -Isrc/third_party -I$(DEPS)/include -I$(OPENSSL)/include \
		-DVR_SVC_ELF='"src/svc/radio_svc.elf"' \
		-o $@ \
		src/player/radio.c src/player/decoders.c src/player/stream.c src/player/game.c \
		src/player/gpu_overlay.c src/player/cover_art.c \
		src/svc/svc_inject.c $(WAVE_SRC) $(WAVE_LIBS) \
		-lkernel_sys -lpthread -lkernel

check: src/player/wave_assets.h
	python3 scripts/check-radio-state.py
	python3 scripts/check-station-gate.py
	python3 scripts/check-core.py
	python3 scripts/check-web.py --sanitize
