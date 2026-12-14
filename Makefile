# Clinic Guardian - build
#
#   make                         host build (Linux/macOS) into build/host
#   make test                    host build + unit tests, ledger tamper test,
#                                status server test, dashboard tests (node)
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
  # libsocket holds the socket API on QNX; drop it if your SDP links
  # sockets from libc and complains it cannot find -lsocket.
  LDLIBS  := -lsocket -lm
else
  CC      ?= cc
  OUT     := build/host
  CFLAGS  ?= -O2 -g
  CFLAGS  += -std=gnu99 -Wall -Wextra -Wno-missing-field-initializers
  LDLIBS  := -lpthread -lm
endif

CORE := cg_types cg_clock cg_ipc cg_sha256 cg_ed25519 cg_devkey cg_gs1 cg_auth cg_verifier cg_ledger cg_alarm cg_power cg_sim cg_meds cg_brain cg_stats cg_status cg_sup cg_http cg_district cg_hw
CORE_OBJS := $(addprefix $(OUT)/,$(addsuffix .o,$(CORE)))
HEADERS := $(wildcard src/*.h)

.PHONY: all qnx test clean demo replays district proof restart audit

all: $(OUT)/clinic-guardian $(OUT)/cg-verify $(OUT)/cg-latency $(OUT)/cg-alarmd $(OUT)/cg-district $(OUT)/cg-restart $(OUT)/cg-audit $(OUT)/cg-scan $(OUT)/cg-hw

qnx:
	$(MAKE) PLATFORM=qnx QNX_ARCH=$(QNX_ARCH) all

$(OUT):
	mkdir -p $@

$(OUT)/%.o: src/%.c $(HEADERS) | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/clinic-guardian: $(CORE_OBJS) $(OUT)/main.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(OUT)/cg-hw: tools/cg_hw.c $(OUT)/cg_hw.o $(OUT)/cg_power.o $(OUT)/cg_types.o | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/cg-scan: tools/cg_scan.c $(OUT)/cg_gs1.o $(OUT)/cg_auth.o $(OUT)/cg_verifier.o $(OUT)/cg_sha256.o | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/cg-verify: tools/cg_verify.c $(OUT)/cg_ledger.o $(OUT)/cg_sha256.o $(OUT)/cg_ed25519.o $(OUT)/cg_devkey.o $(OUT)/cg_clock.o | $(OUT)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(OUT)/cg-latency: tools/cg_latency.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/cg-restart: tools/cg_restart.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/cg-audit: tools/cg_audit.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/cg-alarmd: tools/cg_alarmd.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $<

$(OUT)/cg-district: tools/cg_district.c $(OUT)/cg_district.o $(OUT)/cg_auth.o $(OUT)/cg_gs1.o $(OUT)/cg_sha256.o | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/test_core: tests/test_core.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/test_layer2: tests/test_layer2.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/test_layer3: tests/test_layer3.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/test_devkey: tests/test_devkey.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/test_gs1: tests/test_gs1.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

$(OUT)/test_hw: tests/test_hw.c $(CORE_OBJS) | $(OUT)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDLIBS)

test: all $(OUT)/test_core $(OUT)/test_layer2 $(OUT)/test_layer3 $(OUT)/test_devkey $(OUT)/test_gs1 $(OUT)/test_hw
	$(OUT)/test_core
	$(OUT)/test_devkey
	$(OUT)/test_gs1
	$(OUT)/test_hw
	$(OUT)/test_layer2 $(OUT)/cg-alarmd
	$(OUT)/test_layer3
	sh tests/test_ledger_tamper.sh $(OUT)
	sh tests/test_scan.sh $(OUT)
	sh tests/test_hw_run.sh $(OUT)
	sh tests/test_codelab.sh
	sh tests/test_http.sh $(OUT)
	sh tests/test_audit.sh $(OUT)
	@if command -v node >/dev/null 2>&1; then node tests/test_dashboard.js && node tests/test_layer4.js; \
	 else echo "dashboard tests skipped: node not installed"; fi

demo: all
	rm -f guardian-ledger.log
	$(OUT)/clinic-guardian --scenario demo

clean:
	rm -rf build

# Recorded scenarios for the dashboard's replay mode (works with no backend).
# Five fictional clinics; all data is SIMULATED.
REPLAYS := dashboard/replay
define record
	rm -f $(OUT)/rec/$(1).log $(OUT)/rec/$(1)-feed.log
	$(OUT)/clinic-guardian -s $(2) -t 0 -q --no-color --seed $(3) --clinic-id $(1) \
	  --clinic-name "$(4)" --record-every $(5) --record $(OUT)/rec/$(1).raw.js \
	  -l $(OUT)/rec/$(1).log --alarm-feed $(OUT)/rec/$(1)-feed.log > $(OUT)/rec/$(1).txt
	python3 tools/compact_replay.py $(OUT)/rec/$(1).raw.js $(REPLAYS)/$(1).js --name "$(4)" --place "$(6)"
endef

# The SIMULATED district month (Layer 3) for the dashboard's Medicines view.
district: $(OUT)/cg-district
	mkdir -p results
	$(OUT)/cg-district --json results/district.json --js dashboard/data/district.js

replays: all
	mkdir -p $(OUT)/rec $(REPLAYS)
	$(call record,hornbill,full-night,7,Hornbill Health Post,2,Chiweshe, Mazowe District)
	$(call record,fish-eagle,outage,11,Fish Eagle Clinic,10,Chiweshe, Mazowe District)
	$(call record,kingfisher,fridge-failure,5,Kingfisher Maternity Unit,5,Chiweshe, Mazowe District)
	$(call record,weaverbird,normal,3,Weaverbird Clinic,15,Chiweshe, Mazowe District)
	$(call record,sunbird,demo,9,Sunbird Health Centre,5,Chiweshe, Mazowe District)
	@ls -l $(REPLAYS)

# The alarm-service kill test (real processes, real timing): Never crashes.
# Give LABEL="QNX 8.0 on QEMU" etc. so the dashboard says where it ran.
LABEL ?=
restart: $(OUT)/cg-restart $(OUT)/cg-alarmd
	mkdir -p results
	$(OUT)/cg-restart --rounds 50 --alarmd $(OUT)/cg-alarmd --feed $(OUT)/restart-feed.log \
	  $(if $(LABEL),--label "$(LABEL)") --json results/restart.json --js dashboard/data/restart.js

# The 30-day cold chain record (SIMULATED fridge, real HMAC-sealed ledger)
# for the Cold Chain Proof page and its QR code.
# The record is the 30 days before the day it is made, so it ends before it
# is sealed. PROOF_START=YYYY-MM-DD picks another start.
PROOF_START ?= $(shell date -u -d '30 days ago' +%Y-%m-%d 2>/dev/null || date -u -v-30d +%Y-%m-%d)
proof: all
	mkdir -p $(OUT)/proof results
	rm -f $(OUT)/proof/month.log $(OUT)/proof/month-feed.log $(OUT)/proof/month.raw.js
	$(OUT)/clinic-guardian -s cold-chain-month -t 0 -q --no-color --seed 7 --clinic-id hornbill \
	  --clinic-name "Hornbill Health Post" --start-date $(PROOF_START) --record-every 1440 --record $(OUT)/proof/month.raw.js \
	  -l $(OUT)/proof/month.log --alarm-feed $(OUT)/proof/month-feed.log > $(OUT)/proof/month.txt
	$(OUT)/cg-verify $(OUT)/proof/month.log
	python3 tools/coldchain_proof.py $(OUT)/proof/month.log $(OUT)/proof/month.raw.js \
	  --start $(PROOF_START) --json results/coldchain.json --js dashboard/data/proof.js

# The Night Audit (Layer 4): Guardian attacks itself and seals the result.
# Real processes, signals, timings and checks; fridges and grid SIMULATED.
# The repo copy is sealed into its own fresh ledger so the dashboard can
# re-check every seal. On a clinic device: cg-audit --at 06:00 (every night)
# with --ledger pointing at the guardian's own ledger.
audit: all
	mkdir -p results
	rm -f results/audit-ledger.log
	$(OUT)/cg-audit --ledger results/audit-ledger.log $(if $(LABEL),--label "$(LABEL)") \
	  --json results/audit.json --js dashboard/data/audit.js
