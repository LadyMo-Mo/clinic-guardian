# Build a self-healing sensor service on QNX 8.0 in 30 minutes

You will build three tiny programs and run them on QNX 8.0 in a virtual
machine:

```
  client  --MsgSend("give me a reading")-->  sensor_service   (name: cg_sensor)
          <--MsgReply(4.125 C, SIMULATED)--
                                                   ^
  supervisor  --starts it, waits, starts it again--+   when you kill it
```

Then you kill the sensor service on purpose and watch it come back on its
own, while the client keeps asking. This is the pattern Clinic Guardian
uses for its alarm service: small separate processes that talk by **QNX
message passing**, and a **supervisor** that restarts any part that dies.

**Time:** about 30 minutes once the QNX tools are installed. The first
download and the first virtual machine build take longer, more without
hardware acceleration.

**You need:** a PC with Ubuntu 24.04 (on its own, or in WSL2 on Windows),
about 10 GB free, and a free myQNX account.

## What was run, and where

Honest labels, so you know which steps are proven:

| Step | Status |
| --- | --- |
| Install the SDP, `source qnxsdp-env.sh`, `mkqnximage --build` | **Run** by Moesha Nyoni on Windows 10, WSL2 Ubuntu, 13 Dec 2026 |
| Start QEMU without KVM (Option B below), `ssh`/`scp` on port 2222 | **Run** by Moesha on the same laptop. QNX 8.0.0 x86_64 booted, Clinic Guardian was copied over and ran a full night |
| `supervisor.c` | **Tested** on Linux (it is plain POSIX): a killed program restarted 3 times out of 3 (`tests/test_codelab.sh`) |
| `sensor_service.c`, `client.c` | Written from the QNX 8.0 documentation and **compile-checked** on Linux against stand-in headers. **Not yet run on QNX** - the first QNX run is yours. If a line fails, the fix is usually small |
| Option A (`mkqnximage --run` with KVM) | From the QNX documentation. **Not run** on our setup (Windows 10 WSL has no KVM) |

## Step 1 - Install the QNX SDP 8.0

1. Create a myQNX account at https://www.qnx.com/getqnx and request the free
   non-commercial licence for **QNX SDP 8.0**. You accept its terms
   yourself on QNX's site.
2. Download the **QNX Software Center for Linux** and install **QNX Software
   Development Platform 8.0** into `~/qnx800`. (We used SDP 8.0 with the
   8.0.6 patch.) On Windows, the full step-by-step for WSL2 is in
   [../docs/WINDOWS_SETUP.md](../docs/WINDOWS_SETUP.md).
3. Load the tools. Do this in **every new terminal**:

   ```sh
   source ~/qnx800/qnxsdp-env.sh
   qcc --version
   ```

   `qcc` is QNX's compiler. For a 64-bit PC target it uses the
   `gcc_ntox86_64` toolchain: `qcc -Vgcc_ntox86_64`.

## Step 2 - Start a QNX 8.0 virtual machine

`mkqnximage` builds a ready QNX image for QEMU.

```sh
sudo apt install -y qemu-system-x86
mkdir -p ~/qnxvm && cd ~/qnxvm          # must be an empty folder
mkqnximage --type=qemu --arch=x86_64 --build --run
```

It may ask for your **Ubuntu** password (to set up networking).

**Option A - your PC has KVM** (`ls /dev/kvm` shows a file): the command
above builds the image and boots QNX in this terminal. Find its address
with `mkqnximage --getip` in a second terminal, and use
`qnxuser@<that address>` (no `-p`/`-P` port) in the steps below.

**Option B - no KVM (Windows 10 + WSL, what we used):** the build works,
then starting fails with a KVM error. The image is already in `output/`,
so start QEMU yourself, without KVM. In `~/qnxvm`, as **one line**:

```sh
qemu-system-x86_64 -smp 2 -cpu max -m 1G -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 -netdev user,id=net0,hostfwd=tcp::2222-:22,hostfwd=tcp::8080-:8080 -device virtio-net-pci,netdev=net0 -kernel output/ifs.bin -nographic -serial mon:stdio -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0
```

This is software emulation, so give it 1-3 minutes. When it says
`Startup complete` you can log in (`root` / `root`). QNX's SSH is now at
`localhost` port **2222**. Leave this terminal open; to stop QNX press
**Ctrl+A**, let go, then **X**.

## Step 3 - Get the code

In a second terminal:

```sh
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/LadyMo-Mo/clinic-guardian.git
cd clinic-guardian/codelab
```

Four short files:

- `sensor_msg.h` - the message both sides agree on: a header (the same shape
  as a QNX pulse) and a reply with a reading.
- `sensor_service.c` - `name_attach("cg_sensor")` puts the service in the
  local name space (`/dev/name/local/cg_sensor`). Then it loops on
  `MsgReceive()`. Each request gets a `MsgReply()` with a SIMULATED fridge
  temperature and its own process number. It also answers the "connect"
  message that `name_open()` sends, and the "disconnect" pulse when a client
  goes away.
- `client.c` - `name_open("cg_sensor")`, then `MsgSend()` once a second.
  `MsgSend()` blocks until the reply comes, then carries on: no polling,
  no shared memory, no locks. If the service dies, `MsgSend()` fails at
  once, and the client looks for the name again until it is back.
- `supervisor.c` - plain POSIX: `fork()` + `exec()` the service,
  `waitpid()` until it dies, then start it again at once. If it keeps dying
  right after starting, it waits 2 s between tries, so a broken program
  can't take over the CPU.

## Step 4 - Build for QNX

```sh
make
```

or by hand:

```sh
qcc -Vgcc_ntox86_64 -o sensor_service sensor_service.c
qcc -Vgcc_ntox86_64 -o client client.c
qcc -Vgcc_ntox86_64 -o supervisor supervisor.c
```

## Step 5 - Copy to QNX

Option B (port 2222; the password is `qnxuser`):

```sh
scp -P 2222 sensor_service client supervisor qnxuser@localhost:
```

`scp` takes a capital **-P** for the port, `ssh` a small **-p**. The first
time it asks "Are you sure you want to continue connecting?": type `yes`.

## Step 6 - Run it

Terminal 2, log in and start the supervisor:

```sh
ssh -p 2222 qnxuser@localhost
./supervisor ./sensor_service
```

You should see:

```
supervisor: started ./sensor_service as pid 123
sensor_service: running as pid 123, name /dev/name/local/cg_sensor
```

Terminal 3, log in again and start the client:

```sh
ssh -p 2222 qnxuser@localhost
ls /dev/name/local          # cg_sensor is there
./client
```

```
client: fridge 3.025 C (SIMULATED), reading 1 from pid 123
client: fridge 3.050 C (SIMULATED), reading 2 from pid 123
```

## Step 7 - Kill it, and watch it heal

Terminal 4 (one more `ssh -p 2222 qnxuser@localhost`), with the process
number the service printed:

```sh
kill -9 123
```

`-9` is SIGKILL: the process gets no chance to clean up, like a crash.
In terminal 2:

```
supervisor: pid 123 was killed by signal 9
supervisor: restarted as pid 130, 0.40 ms after it died (restart 1)
sensor_service: running as pid 130, name /dev/name/local/cg_sensor
```

And the client in terminal 3 carries on, now served by the new process:

```
client: MsgSend failed (...) - the service is gone
client: service is back after 12.3 ms without readings
client: fridge 3.025 C (SIMULATED), reading 1 from pid 130
```

(Your numbers will differ. The supervisor's figure is how fast it started
the new process; the client's figure is the real gap, until the new
service answered. On an emulated machine both are slower than on real
hardware.) Kill it a few more times. Then stop everything with **Ctrl+C**.

## What just happened, and why QNX

- **Message passing is the system.** On QNX, drivers, file systems and
  services are ordinary processes that talk with `MsgSend` /
  `MsgReceive` / `MsgReply`. A crash stays inside one process; the kernel
  and the other processes carry on.
- **A blocked client can't hang forever on a dead server.** When the
  service dies, the kernel fails the client's `MsgSend()` straight away,
  so the client can react.
- **Priority travels with the message.** The server thread runs at the
  priority of the client it is serving, so an urgent request is never
  stuck behind unimportant work.
- **Restart is cheap.** Small processes start in milliseconds, so a
  supervisor can make a service "self-healing".

## Where this lives in Clinic Guardian

The same ideas, grown up:

- `src/cg_ipc.c` - the sensor frames go to the safety brain over
  `ChannelCreate` / `ConnectAttach` / `MsgSend` / `MsgReceive` / `MsgReply`
  (behind `#ifdef __QNX__`).
- `src/cg_sup.c` - the supervisor for the alarm service (`cg-alarmd`): it
  restarts it and re-sends every alarm it had not confirmed. On Mo's QNX
  run (QEMU software emulation, no KVM) it was back in 310.1 ms after
  SIGKILL, with 0 alarms lost.
- `src/main.c` - the brain thread asks for `SCHED_FIFO` real-time priority.

## If something goes wrong

| What you see | What to do |
| --- | --- |
| `qcc: command not found` | `source ~/qnx800/qnxsdp-env.sh` in that terminal |
| `mkqnximage` refuses to build | Run it in an **empty** folder (`~/qnxvm`) |
| KVM error when starting | Use Option B, the `qemu-system-x86_64` line |
| `ssh: connect ... refused` | QNX is still booting (slow without KVM); wait and try again |
| `name_attach: Permission denied` | Log in as `root` (password `root`) and run it there |
| `client` waits and prints nothing | The service is not running: start the supervisor first |
| `make: qcc ... not found` on Raspberry Pi 5 | Build with `make QNX_ARCH=aarch64le` for an ARM target |

SPDX-License-Identifier: MIT. Part of Clinic Guardian - a Zeesoo system.
