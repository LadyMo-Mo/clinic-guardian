# Clinic Guardian - build
#
#   make                         host build (Linux/macOS) into build/host
#   make test                    host build + unit tests + ledger tamper test
#   make qnx                     QNX 8.0 build for x86_64 (QEMU), needs the SDP
#   make qnx QNX_ARCH=aarch64le  QNX 8.0 build for Raspberry Pi 5
#   make clean
#
# For the QNX builds, source the SDP environment first
# (e.g. `source ~/qnx800/qnxsdp-env.sh`) so that qcc is on PATH.

QNX_ARCH ?= x86_64

ifeq ($(PLATFORM),qnx)
  CC      := qcc -Vgcc_nto$(QNX_ARCH)
  OUT     := build/qnx-$(QNX_ARCH)
  CFLAGS  ?= -O2 -g
  CFLAGS  += -std=gnu99 -Wall -D_QNX_SOURCE
  LDLIBS  := -lm
else
  CC      ?= cc
  OUT     := build/host
  CFLAGS  ?= -O2 -g
  CFLAGS  += -std=gnu99 -Wall -Wextra -Wno-missing-field-initializers
  LDLIBS  := -lpthread -lm
endif

CORE := cg_types cg_clock cg_ipc cg_sha256 cg_ledger cg_alarm cg_power cg_sim cg_brain
CORE_OBJS := $(addprefix $(OUT)/,$(addsuffix .o,$(CORE)))
HEADERS := $(wildcard src/*.h)

.PHONY: all qnx test clean demo

all: $(OUT)/clinic-guardian $(OUT)/cg-verify

qnx:
	$(MAKE) PLATFORM=qnx QNX_ARCH=$(QNX_ARCH) all

$(OUT):
	mkdir -p $@

$(OUT)/%.o: src/%.c $(HEADERS) | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/clinic-guardian: $(CORE_OBJS) $(OUT)/main.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(OUT)/cg-verify: tools/cg_verify.c $(OUT)/cg_ledger.o $(OUT)/cg_sha256.o $(OUT)/cg_clock.o | $(OUT)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(OUT)/test_core: tests/test_core.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

test: all $(OUT)/test_core
	$(OUT)/test_core
	sh tests/test_ledger_tamper.sh $(OUT)

demo: all
	rm -f guardian-ledger.log
	$(OUT)/clinic-guardian --scenario demo

clean:
	rm -rf build
