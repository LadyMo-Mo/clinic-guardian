# Codelab: self-healing sensor service on QNX 8.0.
# Run after: source ~/qnx800/qnxsdp-env.sh
# Raspberry Pi 5 / ARM target: make QNX_ARCH=aarch64le
QNX_ARCH ?= x86_64
CC = qcc -Vgcc_nto$(QNX_ARCH)
CFLAGS ?= -O2 -Wall

PROGS = sensor_service client supervisor

all: $(PROGS)

sensor_service: sensor_service.c sensor_msg.h
	$(CC) $(CFLAGS) -o $@ sensor_service.c

client: client.c sensor_msg.h
	$(CC) $(CFLAGS) -o $@ client.c

supervisor: supervisor.c
	$(CC) $(CFLAGS) -o $@ supervisor.c

clean:
	rm -f $(PROGS)

.PHONY: all clean
