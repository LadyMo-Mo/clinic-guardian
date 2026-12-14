# Running Clinic Guardian on QNX from a Windows PC

Step by step, for someone who has not done this before. You will:

1. get Ubuntu running inside Windows (WSL2),
2. install the QNX tools (QNX Software Center and the QNX SDP 8.0),
3. make a QNX virtual machine (QEMU),
4. build Clinic Guardian for QNX and run it there,
5. open the dashboard in your Windows browser.

Plan for one to two hours the first time, most of it downloads.

> These steps were written from QNX's documentation and have not yet been
> followed start to finish on a real Windows PC. If a step does not match
> what you see, note what you saw - the fix is usually small.

You type commands into a terminal window and press Enter after each one.
Lines starting with `#` are notes, not commands.

---

## Step 1 - Install Ubuntu 24.04 in WSL2

1. Click Start, type **PowerShell**, right-click it and choose
   **Run as administrator**.
2. Type:

   ```
   wsl --install -d Ubuntu-24.04
   ```

3. Restart the PC when it asks.
4. After the restart an Ubuntu window opens (or open **Ubuntu 24.04** from the
   Start menu). It asks for a new user name and password. Pick something you
   will remember; this password is asked for whenever a command starts with
   `sudo`.

From here on, every command goes into the **Ubuntu** window unless it says
PowerShell.

## Step 2 - Install the tools Ubuntu needs

```
sudo apt update
sudo apt install -y build-essential git curl qemu-system-x86 bridge-utils net-tools libvirt-clients libvirt-daemon-system
sudo usermod -aG kvm $USER
```

Then close the Ubuntu window, and in **PowerShell** type `wsl --shutdown`.
Open Ubuntu again. (This makes the `kvm` group change take effect, so the
QNX virtual machine runs fast.)

Check it worked:

```
ls -l /dev/kvm
groups
```

`/dev/kvm` should exist and `groups` should list `kvm`. If `/dev/kvm` is
missing, virtualization is switched off in the PC's BIOS or Windows; the
virtual machine will still run, only slowly.

## Step 3 - Get a QNX account and licence

1. Go to https://www.qnx.com/getqnx and create a myQNX account.
2. Request the free licence for QNX SDP 8.0 (non-commercial use). You accept
   its terms yourself on QNX's site.
3. Download the **QNX Software Center for Linux** installer. It is a file
   named like `qnx-setup-....-linux.run`.

The download lands in your Windows Downloads folder. Ubuntu can see it at
`/mnt/c/Users/<your Windows user name>/Downloads/`.

## Step 4 - Install the QNX Software Center and the SDP 8.0

```
cd ~
cp /mnt/c/Users/<your Windows user name>/Downloads/qnx-setup-*-linux.run .
chmod +x qnx-setup-*-linux.run
./qnx-setup-*-linux.run
```

On Windows 11 a Software Center window opens. Sign in with your myQNX
account, then install **QNX Software Development Platform 8.0** into the
suggested folder, `~/qnx800`. If no window appears, the Software Center also
has a command-line tool, `qnxsoftwarecenter_clt`, in its install folder; run
it with `-help` to see how to install the SDP from the terminal.

When it has finished, load the QNX tools:

```
source ~/qnx800/qnxsdp-env.sh
qcc --version
```

`qcc --version` should print a version. You need the `source` line in every
new Ubuntu window before using QNX tools.

## Step 5 - Make and start the QNX virtual machine

```
mkdir -p ~/qnxvm
cd ~/qnxvm
mkqnximage --type=qemu --arch=x86_64 --build --run
```

The first build takes a few minutes. The QNX machine starts in this window.
Log in as `root` (password `root`) if it asks. Leave this window open: closing
it stops the virtual machine.

Open a **second** Ubuntu window for everything else, and in it:

```
source ~/qnx800/qnxsdp-env.sh
cd ~/qnxvm
mkqnximage --getip
```

Write down the address it prints, for example `172.31.1.11`. Below it is
written as `<VM-IP>`.

Check you can log in to it from Ubuntu:

```
ssh qnxuser@<VM-IP>
```

The password is `qnxuser`. Type `exit` to come back.

(To stop the virtual machine later: `cd ~/qnxvm` then `mkqnximage --stop`.)

### Step 5b - No KVM? Start QEMU yourself (what we used on Windows 10)

On Windows 10, WSL2 has no `/dev/kvm`. Then `mkqnximage --build --run`
builds the image fine (it may ask for your Ubuntu password to set up
networking), but starting it fails with a KVM error, and `mkqnximage` has
no option to turn KVM off. The image is already in `~/qnxvm/output/`, so
start QEMU by hand, in software emulation. In `~/qnxvm`, as **one line**:

```
qemu-system-x86_64 -smp 2 -cpu max -m 1G -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 -netdev user,id=net0,hostfwd=tcp::2222-:22,hostfwd=tcp::8080-:8080 -device virtio-net-pci,netdev=net0 -kernel output/ifs.bin -nographic -serial mon:stdio -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0
```

Booting takes 1-3 minutes. It is ready when it prints
`Startup complete` with `QNX 8.0.0 x86_64`. Log in as `root` / `root`.
To stop it: **Ctrl+A**, let go, then **X**.

With this command the QNX machine is reached on **localhost port 2222**
(SSH) and **8080** (the dashboard), so in the steps below use:

| Instead of | Use |
| --- | --- |
| `ssh qnxuser@<VM-IP>` | `ssh -p 2222 qnxuser@localhost` |
| `scp ... qnxuser@<VM-IP>:cg/` | `scp -P 2222 ... qnxuser@localhost:cg/` (capital `-P`) |
| `http://<VM-IP>:8080` | `http://localhost:8080` |

This is the exact path Mo used on 13 Dec 2026. Everything ran, only
slowly: timings from software emulation are not real-time figures.

## Step 6 - Get Clinic Guardian and build it for QNX

In the second Ubuntu window:

```
cd ~
git clone https://github.com/LadyMo-Mo/clinic-guardian.git
cd clinic-guardian
make test          # optional: builds and tests the Linux version first
make qnx
ls build/qnx-x86_64
```

The last line should list `clinic-guardian`, `cg-verify`, `cg-latency`,
`cg-alarmd` and `cg-district`.

If `make qnx` stops with **cannot find -lsocket**: open the `Makefile`, find
the line `LDLIBS  := -lsocket -lm` in the QNX part, change it to
`LDLIBS  := -lm`, save, and run `make qnx` again.

## Step 7 - Copy it to the QNX machine

```
ssh qnxuser@<VM-IP> mkdir -p cg/results
scp build/qnx-x86_64/* qnxuser@<VM-IP>:cg/
scp -r dashboard qnxuser@<VM-IP>:cg/
scp results/latency.json qnxuser@<VM-IP>:cg/results/
```

## Step 8 - Run it on QNX

Log in and go to the folder:

```
ssh qnxuser@<VM-IP>
cd cg
```

The demo day, and a check of its tamper-proof record:

```
./clinic-guardian
./cg-verify guardian-ledger.log
```

The latency proof (takes about half a minute):

```
./cg-latency --label "QNX 8.0 on QEMU" --js latency-qnx.js
```

The full night with the live dashboard (about 2.5 minutes, keeps serving
until you press Ctrl-C):

```
./clinic-guardian --scenario full-night --http 8080 --tick-ms 200
```

## Step 9 - Open the dashboard in your Windows browser

While the full night is running, open a **third** Ubuntu window and type:

```
ssh -N -L 8080:127.0.0.1:8080 qnxuser@<VM-IP>
```

Enter the password `qnxuser`. It looks like nothing happens - that is right;
leave it open. Now open your browser in Windows and go to:

http://localhost:8080

The badge at the top should say **LIVE**. Use the tabs for the nurse view,
the district view, the clinic map and the latency panel.

When you are done: Ctrl-C in the third window, then Ctrl-C in the window
running the guardian.

## Step 10 - Bring the QNX latency results back

In the second Ubuntu window (not logged in to QNX), from the
`clinic-guardian` folder:

```
scp qnxuser@<VM-IP>:cg/latency-qnx.js dashboard/data/latency-qnx.js
scp qnxuser@<VM-IP>:cg/results/latency.json results/latency-qnx.json
```

Open `dashboard/index.html` (in Windows: `\\wsl$\Ubuntu-24.04\home\<user>\clinic-guardian\dashboard\index.html`)
and the latency panel shows QNX beside Linux.

## The dashboard without QNX

Any time, with nothing running, double-click `dashboard/index.html`. It plays
recorded runs of five made-up clinics (replay mode).

## If something goes wrong

| What you see | What to do |
| --- | --- |
| `qcc: command not found` | Run `source ~/qnx800/qnxsdp-env.sh` in that window. |
| `mkqnximage` is very slow, or warns about KVM | Step 2's `kvm` group step, then `wsl --shutdown` in PowerShell. |
| `ssh: connect ... refused` or times out | The virtual machine is not running or has another address: `mkqnximage --getip` again. |
| Browser says it cannot reach localhost:8080 | The guardian is not running with `--http 8080`, or the window from step 9 was closed. |
| Dashboard badge says REPLAY | The browser cannot reach the guardian; it is showing the recording. Check step 9. |
| The latency tool says real-time priority was REFUSED | Run `cg-latency` as root (log in with `ssh root@<VM-IP>`, password `root`). |
