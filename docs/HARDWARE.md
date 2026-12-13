# Clinic Guardian - hardware

The guardian runs on the simulated clinic by default. Two small driver
interfaces (`src/cg_hw.c`) let it read **real temperature probes** and switch
**real relays** instead, without changing the safety brain. Everything on this
page is a plan for a bench or pilot build: nothing here has been wired in a
clinic, and the guardian is not a certified medical device (see
[SAFETY.md](SAFETY.md)).

## The two interfaces

**Sensor driver** - "give me one temperature in °C, or tell me the probe is
faulty". A probe that cannot be read, fails its checksum, gives the DS18B20's
85 °C power-on value, or reports something impossible (below -55 °C or above
125 °C) is a **fault**, never a temperature: the guardian marks the probe
failed and its own rule raises the "probe not responding" alarm. A reading
that never changes for 15 minutes still trips the stuck-probe alarm.

| Spec | Reads | Where it fits |
| --- | --- | --- |
| `sim` | the simulation (default) | demo, tests |
| `file:PATH` | a text file holding `4.56` | a QNX resource manager, e.g. `/dev/guardian/temp0` |
| `w1:PATH` | Linux 1-wire `w1_slave` (DS18B20) | Raspberry Pi 5 running Raspberry Pi OS |
| `milli:PATH` | Linux hwmon `temp1_input` (millidegrees) | any probe with a Linux hwmon driver |
| `mcp9808:/dev/i2c-1[:0x18]` | an MCP9808 over I2C | Raspberry Pi 5 on Linux (the QNX build answers "use file:PATH") |

On QNX the usual way to talk to a sensor is a **resource manager**: a small
driver process that owns the I2C or 1-wire bus and publishes the
temperature as a path in the file system. The guardian then reads it with
`file:PATH`, so the guardian itself has no board-specific code. That
resource manager is **not written yet**; it is the next piece for a QNX
pilot on the Raspberry Pi 5.

**Relay driver** - "switch this channel on or off, and tell me if it
worked".

| Spec | Talks to |
| --- | --- |
| `sim` | nothing - remembers the state (default for tests) |
| `modbus:HOST[:PORT[:UNIT]]` | a Modbus TCP smart relay: function 05 (write single coil), port 502 and unit 1 by default |

Every write waits for the relay's echo. A refusal (a Modbus exception), a
wrong answer or no answer is reported to the console and the ledger, and
the guardian tries again every 5 minutes until the relay matches the power
command.

## The safety rules built into the relay layer

1. **Life support has no relay.** The oxygen concentrator, the incubator
   and the guardian itself are wired straight to the protected supply. The
   relay layer refuses to switch a life-support load even if someone maps
   one to a channel (`tests/test_hw.c` checks this).
2. **Normally-closed wiring.** Every other load sits on the relay's
   normally-closed (NC) contact. The guardian energises the coil to *cut* a
   load. If the guardian stops, loses its network or the relay loses its
   coil power, every load stays powered - the clinic simply loses the
   battery saving, not the equipment.
3. **Fridges coast only at the battery reserve**, and only while well inside
   their safe band (see the power triage in the README). The relay just
   carries out that decision.

Channel map (`cg-hw map`):

| Load | Relay |
| --- | --- |
| guardian, oxygen, incubator | none - straight to the protected supply |
| vaccine fridge | channel 0, NC |
| blood fridge | channel 1, NC |
| delivery lights | channel 2, NC |
| sterilizer | channel 3, NC |
| office | channel 4, NC |
| cooling | channel 5, NC |

## Wiring (bench build)

```
               +---------------- protected supply (inverter output) ----------------+
               |                                                                    |
               +--> oxygen concentrator   (no relay)                                |
               +--> incubator             (no relay)                                |
               +--> guardian: Raspberry Pi 5 + its own small UPS (no relay)         |
               |                                                                    |
               +--> relay COM0 --NC0--> vaccine fridge                              |
               +--> relay COM1 --NC1--> blood fridge                                |
               +--> relay COM2..5 -NC-> lights, sterilizer, office, fans            |
                                                                                    |
 Raspberry Pi 5                               Modbus TCP relay board                |
   Ethernet ------------- network switch ------- Ethernet (static IP)               |
   GPIO4  (pin 7)  --+-- DS18B20 data (each fridge probe; 4.7 kΩ to 3.3 V)          |
   3.3 V  (pin 1)  --+-- DS18B20 VDD                                                |
   GND    (pin 9)  ----- DS18B20 GND                                                |
   GPIO2/3 (pins 3/5) -- MCP9808 SDA/SCL (incubator air probe, optional)           |
```

- **1-wire probes:** turn on the 1-wire bus on GPIO4 (Raspberry Pi OS:
  `dtoverlay=w1-gpio` in `config.txt`). Several waterproof DS18B20 probes can
  share the one data line; each shows up as
  `/sys/bus/w1/devices/28-xxxxxxxxxxxx/w1_slave`. Put the probe in a small
  bottle of glycol or water in the middle shelf, as vaccine fridge
  guidance recommends, so it reads the vaccine temperature and not the air
  near the door.
- **Relay board:** give it a fixed address on the clinic's own network, not
  the internet. Mains wiring through the relay board is work for a
  qualified electrician, with a fuse per channel and the board's own
  ratings respected (a sterilizer or compressor start current is far above
  its running current; use a contactor for heavy loads).
- **The guardian's own power:** a small UPS or power bank HAT for the Pi, so
  the guardian keeps watching and keeps its ledger when the inverter
  switches over.

Try it on the bench first:

```sh
build/host/cg-hw read w1:/sys/bus/w1/devices/28-0000075a1b2c/w1_slave 5
build/host/cg-hw relay modbus:192.168.1.50 sterilizer off
build/host/cg-hw relay modbus:192.168.1.50 sterilizer on
build/host/clinic-guardian -s normal -t 60000 \
    --sensor vaccine_fridge=w1:/sys/bus/w1/devices/28-0000075a1b2c/w1_slave \
    --relay modbus:192.168.1.50
```

`-t 60000` runs the simulated clinic in real time (one minute per minute),
which is what a real probe and relay need. The power and battery are still
simulated until a battery monitor driver is added.

## Parts list (approximate)

Prices are rough guides in US dollars from common online sellers at the time
of writing. They vary a lot by country, supplier and import costs, so check
local suppliers before buying. Nothing here was bought for this project.

| Part | Qty | Approx. each | Notes |
| --- | --- | --- | --- |
| Raspberry Pi 5 (4 GB) | 1 | $60-70 | runs QNX 8.0 or Raspberry Pi OS |
| Official 27 W USB-C power supply | 1 | $12-15 | |
| microSD card, 32 GB, good brand | 1 | $8-12 | |
| UPS / battery HAT for the Pi | 1 | $25-50 | keeps the guardian up during switch-over |
| Case with cooling | 1 | $10-20 | |
| Waterproof DS18B20 probe (1-3 m lead) | 3 | $3-8 | one per fridge, one spare |
| 4.7 kΩ resistor, terminal block | 1 set | $1-3 | 1-wire pull-up |
| MCP9808 breakout (optional) | 1 | $5-8 | incubator air check, I2C |
| Modbus TCP relay board, 8 channels | 1 | $40-120 | Ethernet, NC contacts rated for the loads |
| Contactors for heavy loads (sterilizer, cooling) | 2 | $15-30 | driven by the relay, rated for the motor or heater |
| DIN rail enclosure, fuses, cable | 1 set | $30-60 | electrician's choice |
| Small network switch | 1 | $15-25 | if the clinic has none |

Rough total for a bench build: about **$230-450**, before the electrician's
work and before any certified probe a health programme may require.

## Where this is in the code

- Drivers: `src/cg_hw.h`, `src/cg_hw.c`
- Hooked into the guardian: `--sensor` and `--relay` in `src/main.c`
  (`hw_read_sensors`, `hw_apply_relays`); every change of state is a
  `HARDWARE` line in the signed ledger
- Bench tool: `tools/cg_hw.c` (`cg-hw`)
- Tests: `tests/test_hw.c` (formats, faults, the life-support guard, Modbus
  frames and a real Modbus exchange with a fake relay on this machine) and
  `tests/test_hw_run.sh` (a whole night with a probe file, a missing probe
  and an unreachable relay)
