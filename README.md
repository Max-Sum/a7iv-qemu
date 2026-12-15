# a7iv-qemu

Full-system QEMU 11.1.4 emulator for the **Sony ILCE-7M4 (A7 IV)** (`CXD90057` / BIONZ XR, 4× Cortex-A35 AP + 4× Cortex-A9 CP).

The A7 IV shares the `CXD90057` SoC with the ILCE-6700, so this repository builds two A7 IV QEMU machines on top of [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) (vendored verbatim in `upstream-a6700/`, commit `c9ac65c`, GPL-2.0-or-later):
- **`sony-a7m4`** ([`hw/arm/sony-a7m4.c`](hw/arm/sony-a7m4.c)) — A7 IV AP machine (subtype of `sony-a6700`)
- **`sony-a7m4-cp`** ([`hw/arm/sony-a7m4-cp.c`](hw/arm/sony-a7m4-cp.c)) — A7 IV CP machine (subtype of `sony-a6700-cp`)

All A7 IV-specific peripherals, key maps, dials, touch controller, and generic PCIe DMA link code live in `hw/arm/sony-a7m4.c` and `hw/arm/sony-a7m4-cp.c`, wired to the untouched `upstream-a6700/` base via the minimal hook patch [`patches/a6700-a7m4-hooks.patch`](patches/a6700-a7m4-hooks.patch).

> **Legal notice:** This repository contains **no Sony firmware, binaries, keys, or camera dumps**. You must supply your own legally obtained firmware files and camera data under `inputs/` (git-ignored).

---

## Feature Support Matrix

Status legend: ✅ Working · ⚠️ Partial / Stand-in · ❌ Not yet implemented

| Category | Status | Details |
|---|---|---|
| **AP Linux & Userspace (`sony-a7m4`)** | ✅ Working | 4-core Cortex-A35 boots stock v6.02 kernel, `init2`, `im.elf`, `av-cam` (LIRO), `AppFw`/`MPR` (202/226 `im.elf` threads active). |
| **CP RTOS Co-Simulation (`sony-a7m4-cp`)** | ✅ Working | 4-core TOPPERS (`cpapp-b.bin`) runs in lockstep with AP over PCIe DMA (`cp-link-generic`) and reaches the shooting screen (`rep_shooting -> scr0132_0002`). |
| **Display — OSD Overlay (AP)** | ✅ Working | Live AP-side GPE OSD alpha framebuffer is rendered in the browser via `tools/osd_web.py`. |
| **Display — Live View & Video Plane (CP)** | ❌ Not implemented | **No live view video.** On real hardware, the LCD/EVF display pipeline is driven by the CP/ISP side, and the AP outputs an alpha OSD overlay composited on top. Currently only the AP OSD overlay is displayed (planned for **M6**). |
| **Camera Sensor / ISP / Lens Input** | ❌ Not implemented | No virtual image sensor input, ISP pipeline, shutter capture, or E-mount lens protocol (planned for **M6**). |
| **Physical Controls & Touch** | ✅ Working | AP keys (`OK`/arrows/joystick/`C1`), CP keys (`REC`/`C2`/`C3`/`Fn`/`C4` + `MENU`/`PLAY` stand-in), front/rear dials, control wheel, Still/Movie/S&Q collar, mode dial (partial), I2C touch panel (`0x20` / `INTID 0x134`), and browser control panel (`tools/osd_web.py`). |
| **Storage (SD / CFexpress A) & Settings** | ❌ Not implemented | Dual card slots are not modelled yet; eMMC runs with `snapshot=on` by default (planned for **M5**). |
| **Connectivity (Wi-Fi / BT / USB Remote)** | ❌ Not implemented | Empty SDIO host stand-in (`sdio-host=on`) only; no BCM4339 Wi-Fi, Bluetooth, or USB remote/streaming. |
| **Offline Firmware Updater (CFW)** | ❌ Not implemented | `nflasha1` updater kernel flow & FDAT flashing not yet run end-to-end (planned for **M7**). |

---

## Prerequisites & Build

Requirements:
- Standard QEMU build toolchain (`meson`, `ninja`, `pkg-config`, `glib2`, `pixman`, Python 3.9+)
- `dosfstools` (`mkfs.fat`) for building the virtual eMMC image (`brew install dosfstools` on macOS, `apt install dosfstools` on Debian/Ubuntu)
- `qemu-11.1.4.tar.xz` source tarball

```sh
mkdir -p third_party
curl -L https://download.qemu.org/qemu-11.1.4.tar.xz -o third_party/qemu-11.1.4.tar.xz
tar -xf third_party/qemu-11.1.4.tar.xz -C third_party
./build.sh
```

`build.sh` installs the verbatim `upstream-a6700/` files into `third_party/qemu-11.1.4/`, copies `hw/arm/sony-a7m4.c` and `hw/arm/sony-a7m4-cp.c`, enables `CONFIG_DESIGNWARE_I2C`, applies `patches/*.patch`, and builds:

```text
third_party/qemu-11.1.4/build/qemu-system-aarch64
```

You can override the QEMU source tree path with `QEMU_SRC=/path/to/qemu-11.1.4 ./build.sh`.

---

## Preparing Firmware Inputs (`inputs/`, git-ignored)

Place your extracted A7 IV firmware and camera files under `inputs/`:

| Path | Description |
|---|---|
| `inputs/vmlinux.bin` | AP Linux kernel image |
| `inputs/initrd.img` | AP initrd (`nflasha3`) |
| `inputs/cxd90057.dtb` | Device tree blob |
| `inputs/kemco.txt` | Kernel command line |
| `inputs/av-cam.bin` | AV-CAM / LIRO binary |
| `inputs/cp/cpapp-b.bin` | CP TOPPERS binary (for co-sim) |
| `inputs/Backup.bin` | Camera backup / calibration data |
| `inputs/fw602/` | Decoded firmware update payload (`plain.bin`, `partinf.conf`, `mount.conf`, `nflasha*`) |
| `inputs/camera/setting/` | Optional: camera `/setting` directory (recommended for real settings & `nflasha1` `dat2`/`dat3`) |

### 1. Extract the `0800_appli` overlay from `plain.bin`

```sh
python3 tools/mk_appli.py inputs/fw602/plain.bin inputs/fw602/appli
```

This unpacks fonts, `/etc/passwd`, and lens assets needed by `libObj` (`TextRM_loadFont`) and `AppFw`.

### 2. Build the virtual eMMC image (`inputs/emmc.img`)

```sh
SETTING_DIR=inputs/camera/setting APPLI_DIR=inputs/fw602/appli tools/mk_emmc.sh
```

`tools/mk_emmc.sh` constructs the Sony `8246` partition table from `partinf.conf`, populates update partitions, copies `dat2`/`dat3` into `nflasha1` (when present under `inputs/camera/nflasha1`), and copies the `0800_appli` tree into `nflasha10` and `nflasha18`.

### 3. Build CP fixtures (for AP + CP co-simulation)

```sh
python3 tools/mk_cp_fixtures.py
```

---

## Running

### AP + CP Co-Simulation (Recommended)

```sh
AP_OPTS=",sdio-host=on" LOCKSTEP=2000000 KEEP_ON_CRASH=1 python3 tools/cosim.py 500 runs/demo
```

Logs and sockets are written under `runs/demo/`:
- `runs/demo/ap/uart0.log` — AP kernel & userspace console log
- `runs/demo/ap/console.sock` — interactive guest shell socket (`python3 tools/gsh.py runs/demo/ap "ps"`)
- `runs/demo/ap/monitor.sock` / `runs/demo/cp/monitor.sock` — QEMU HMP control sockets (`python3 tools/hmp.py ...`)

### Live OSD Web Control Panel

While a co-simulation run is active, start the built-in web UI (Python stdlib only, no external packages):

```sh
python3 tools/osd_web.py runs/demo/ap --port 8765
```

Open `http://127.0.0.1:8765` in your browser to view the live AP OSD overlay and interact via buttons, joystick, dials, keyboard shortcuts, or clicking directly on the canvas (touch input).

### Standalone AP Boot

```sh
SMP=4 MACHINE_OPTS=",crypt-window-wait=off,pcie-link-gen3=on" ./run.sh 120 runs/ap-only
```

- `QLOG=unimp` enables unimplemented-device logging (verbose).
- `PERSIST=1` writes eMMC changes back to `inputs/emmc.img` instead of using QEMU `snapshot=on`.
- Standalone AP reaches kernel, `init2`, `im.elf`, `av-cam`, USB, and `stella` heap setup, then waits for CP.

---

## Repository Layout

```text
.
├── build.sh                     # Installs machines, applies patches, builds qemu-system-aarch64
├── run.sh                       # Standalone AP launcher (sony-a7m4)
├── hw/arm/
│   ├── sony-a7m4.c              # Sony ILCE-7M4 AP machine & board peripherals
│   └── sony-a7m4-cp.c           # Sony ILCE-7M4 CP machine, keys, dials, ADC & I2C touch
├── patches/
│   ├── a6700-a7m4-hooks.patch   # Minimal hook points bridging upstream-a6700 to sony-a7m4*.c
│   ├── qemu-icount-div.patch    # QEMU core icount fix
│   └── qemu-rr-kick.patch       # QEMU core round-robin kick fix
├── tools/
│   ├── cosim.py                 # Lockstep AP + CP co-simulation launcher
│   ├── osd_web.py               # Self-contained live OSD viewer & interactive control panel
│   ├── mk_appli.py              # Self-contained UDTRFIRM 0800_appli extractor
│   ├── mk_emmc.sh               # Sony 8246 eMMC image builder
│   ├── mk_cp_fixtures.py        # CP memory/loader fixture generator
│   ├── cp_run.sh                # Standalone CP launcher (sony-a7m4-cp)
│   ├── cp_log_trace.c           # A7 IV TCG trace plugin (AArch32/AArch64 + sig probes)
│   ├── gsh.py                   # Execute shell commands over guest console.sock
│   ├── hmp.py                   # Send commands to QEMU HMP monitor socket
│   ├── imdiff.sh                # Compare guest im.elf threads against camera reference
│   └── apcrash.py / cplog.py / sigs.py / slots.py  # Diagnostics & log inspection
└── upstream-a6700/              # Verbatim AlphaPrism-dev/emulators sony-a6700 base (c9ac65c)
```

---

## Roadmap & Milestones

Status legend: ✅ done · ⚠️ partial / worked around · ⬜ open

- **M1: Stock firmware boots to `im.elf` without crashing** ✅
  - Real `/setting` and `SMP=4` resolve the duplicate `osal_ulogio` proc node and `dmm.ko` BUG; MWF fixed-area handoff works; eMMC write timeout is worked around via `crypt-window-wait=off`.
- **M2: Multi-core AP + AV-CAM + CP co-simulation runs to UI** ✅
  - 4-core AP (`SMP=4`), hardware timer interrupts, `av-cam` (LIRO), and TOPPERS CP (`cpapp-b.bin`) linked over PCIe reach the shooting screen (`rep_shooting -> scr0132_0002`) with 202 `im.elf` threads and stay up without crashing.
- **M3: AP OSD rendering & live viewer** ✅
  - Live AP-side GPE OSD framebuffer scanout and browser viewer (`tools/osd_web.py`).
- **M4: Controls & interactive UI** ✅
  - AP & CP buttons (`qom-set /machine key <name> press|release`), front/rear dials & control wheel (`jog`), Still/Movie/S&Q collar & mode dial (`adc`), FocalTech I2C touch screen (`0x20` / `INTID 0x134`), and web control panel (`tools/osd_web.py`).
- **M5: Storage & persistent settings** ⬜
  - Dual SD / CFexpress Type A slot models and verifying settings written back to eMMC survive a reboot.
- **M6: Camera sensor input & CP live view display compositing** ⬜ *(long-term)*
  - Virtual camera sensor / ISP frame input so live view monitoring becomes active on CP.
  - CP-side display output pipeline (LCD & EVF timing/video plane) with the AP OSD alpha overlay composited on top of the CP video plane, matching real hardware architecture.
- **M7: Offline CFW validation** ⬜ *(long-term)*
  - End-to-end updater flow (`nflasha1` updater kernel writing FDAT and rebooting into the updated system).

---

## Known Limitations & Stand-ins

To keep reverse-engineering evidence transparent, temporary stand-ins in the C models are marked with `LOOKAHEAD` comments:

- **No live view / camera input**: Only the AP OSD alpha plane is rendered; the background behind OSD elements is blank because CP live view and camera sensor input are not yet modelled (M6).
- **MENU on shooting screen**: `MENU` opens the main menu from playback and closes the Fn menu on the shooting screen, but does not open the main menu directly from the shooting screen yet (likely gated on live-view / sensor monitoring readiness).
- **Mode dial positions**: `adc 1 4 0x80` + `adc 1 5 0x3ff` (with collar on photo) selects Intelligent Auto; remaining mode-dial ADC bands are not yet mapped.
- **MENU / PLAY sub-micro stand-in**: `MENU` and `PLAY` currently write the sub-micro CAkey word directly into the CP state block (`0xF537C0`) instead of emulating the sub-micro MCU.
- **Touch calibration stand-in**: VGA touch calibration multipliers (`0x1484D3E` / `0x1484D46`, from Backup `0x7B0018`/`19`) are injected on the first touch because that Backup block is not yet populated in the CP fixture.
- **WLAN stand-in**: `sdio-host=on` exposes an empty SDHCI controller at `0xF10D8000` (SPI 178), and `mk_emmc.sh` sets `ulogio` `FLTA=1` (`ULOGIO_FLTA=0` to disable) so `loadWlanHostDrivers_bcm4339` returns `-1` cleanly instead of trapping.
- **eMMC write timing**: Requires `crypt-window-wait=off` to avoid eMMC write timeouts.
- **Non-fatal kernel logs**: `PCIe:STALL:dw_pcie_read` backtraces from `pcie_pme_work_fn` appear periodically in `uart0.log` and are harmless.

---

## License & Credits

- Machine C sources (`hw/arm/sony-a7m4.c`, `hw/arm/sony-a7m4-cp.c`, and `upstream-a6700/hw/arm/*.c`) are licensed under **GPL-2.0-or-later** (see [`LICENSE`](LICENSE)).
- Based on the `sony-a6700` research machine from [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) (commit `c9ac65c`).
