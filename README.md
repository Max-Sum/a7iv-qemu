# a7iv-qemu

Full-system QEMU 11.1.4 emulator for the **Sony ILCE-7M4 (A7 IV)** (`CXD90057` / BIONZ XR, 4× Cortex-A35 AP + 4× Cortex-A9 CP).

The A7 IV shares the `CXD90057` SoC with the ILCE-6700, so this repository builds two A7 IV QEMU machines on top of [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) (vendored verbatim in `upstream-a6700/`, `main` commit `397cf29`, GPL-2.0-or-later):
- **`sony-a7m4`** ([`hw/arm/sony-a7m4.c`](hw/arm/sony-a7m4.c)) — A7 IV AP machine (subtype of `sony-a6700`, default 4 CPUs / 4 GiB RAM, with CXD90057 live hardware models aligned with `emulators#9`)
- **`sony-a7m4-cp`** ([`hw/arm/sony-a7m4-cp.c`](hw/arm/sony-a7m4-cp.c)) — A7 IV CP machine (subtype of `sony-a6700-cp`, with live CP MMU windows `cp-live-windows` / `cp-memcfg4-device`)
- **`sony-a6700-darwin`** (from `upstream-a6700/`) — Cortex-M3 Darwin sub-MCU machine (`darwin_core.bin`) over AP SIO ch0 (`darwin-link`)

All A7 IV-specific peripherals, key maps, dials, touch controller, BCM4339 SDIO Wi-Fi model, and generic PCIe DMA link code live in `hw/arm/sony-a7m4.c`, `hw/arm/sony-a7m4-cp.c`, and `hw/misc/a7m4-bcm4339.c`, wired to the untouched `upstream-a6700/` base via the minimal hook patch [`patches/a6700-a7m4-hooks.patch`](patches/a6700-a7m4-hooks.patch).

> **Legal notice:** This repository contains **no Sony firmware, binaries, keys, or camera dumps**. You must supply your own legally obtained firmware files and camera data under `inputs/` (git-ignored).

---

## Feature Support Matrix

Status legend: ✅ Working · ⚠️ Partial / Stand-in · ❌ Not yet implemented

| Category | Status | Details |
|---|---|---|
| **AP Linux & Userspace (`sony-a7m4`)** | ✅ Working | 4-core Cortex-A35 boots stock v6.02 kernel, `init2`, `im.elf`, `av-cam` (LIRO), `AppFw`/`MPR` (202/226 `im.elf` threads active). |
| **CP RTOS Co-Simulation (`sony-a7m4-cp`)** | ✅ Working | 4-core TOPPERS (`cpapp-b.bin`) runs in lockstep with AP over PCIe DMA (`cp-link-generic`) and reaches the shooting screen (`rep_shooting -> scr0132_0002`). |
| **Display — OSD Overlay (AP)** | ✅ Working | Live AP-side GPE OSD alpha framebuffer is rendered in the browser via `tools/osd_web.py`. |
| **Display — Live View & Video Plane (CP)** | ⚠️ Partial | CP display output (`cp-disp-latch`), video output transmitter (`cp-vout-ready`), and VPH frame-sync timing (`cp-vph-ext-window` / `cp-vph-u2-compare` / `cp-vph-sync-frame`) models are active from `emulators#3`; virtual sensor input & composited CP video scanout are still open for **M6**. |
| **Camera Sensor / ISP / Lens Input** | ❌ Not implemented | No virtual image sensor input, ISP pipeline, shutter capture, or E-mount lens protocol (planned for **M6**). |
| **Physical Controls & Touch** | ✅ Working | AP keys (`OK`/arrows/joystick/`C1`), CP keys (`REC`/`C2`/`C3`/`Fn`/`C4` + `MENU`/`PLAY` over full-duplex SIO ch 5 Front sub-MCU peer), front/rear dials, control wheel, Still/Movie/S&Q collar, mode dial (partial), I2C touch panel (`0x20` / `INTID 0x134`), and browser control panel (`tools/osd_web.py`). |
| **Storage (SD / CFexpress A) & Settings** | ✅ Working | Dual UHS-I / Class 10 / U3 / V30 SD slots (`sd-slots=on`: `mmc0` Slot 2 + `mmc1` Slot 1 with SDHCI Auto-CMD23 & live SCU CD), CFexpress Type A DesignWare PCIe RC + Synopsys PHY wrapper + MSI + Hotplug (`pcie-m0=on` + NVMe Gen3 x1 + `GPIO 17.20`), and CP Front sub-MCU SIO5 media events + live RTC (`cp-camv-sync=on,cp-sio-xfer=on,cp-sio-peer-bonobo=on`). |
| **Connectivity (Wi-Fi / BT / USB)** | ⚠️ Partial | Broadcom BCM4339 SDIO Wi-Fi + SDHCI host (`sdio-host=on`, `0xF10D8000`, `bcmdhd.ko` probes cleanly with `ULOGIO_FLTA=0`) and DWC3 USB gadget (`dwc3-gadget=on`) are modelled; Bluetooth and host-bridged Wi-Fi/USB remote transport are not yet wired. |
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

`build.sh` installs the verbatim `upstream-a6700/` files into `third_party/qemu-11.1.4/`, copies `hw/arm/sony-a7m4.c`, `hw/arm/sony-a7m4-cp.c`, and `hw/misc/a7m4-bcm4339.{c,h}`, enables `CONFIG_DESIGNWARE_I2C` and `CONFIG_PL022`, applies `patches/*.patch`, and builds:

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
| `inputs/cp/bonobo.bin` | Bonobo IS/lens DSP image (extracted from `nflasha3` at `0x00c38000`, preloaded at `0x09108000` for SIO ch 4) |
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

### Interactive Session CLI (Recommended for Verification & Agents)

> **Boot time note:** Cold booting lockstep AP and CP co-simulation to the first OSD frame takes 60 to 90 seconds. Pass `--fast` to run hybrid mode (AP 4-thread MTTCG with `x-cnt-no-bql=on` and CP `-icount shift=1` with `cp-rr-slice-ns=2000000`), which boots in 44 to 48 seconds. Boot once with `tools/emu.py start`, keep the session running, and send keys or inspect PNG screenshots in 1 to 2 seconds per turn instead of restarting QEMU for each check.

```sh
# 1. Boot once in the background and wait until OSD is ready (idempotent if already running)
python3 tools/emu.py start --name demo
# Optional: --fast --inputs <dir> --sd1 <img1> --sd2 <img2> --cfx <img3> --web-port 8765 --restart

# 2. Interact and inspect PNG screenshots (auto-waits for OSD update and outputs PNG path)
python3 tools/emu.py key MENU
python3 tools/emu.py key DOWN DOWN OK
python3 tools/emu.py dial FRONT+ 2       # FRONT+/-, REAR+/-, WHEEL+/-
python3 tools/emu.py touch 360 240       # 0..719 x 0..479
python3 tools/emu.py shot /tmp/osd.png   # capture PNG without sending input
python3 tools/emu.py screens             # list AP 'open screen:' transitions
python3 tools/emu.py gsh "ps"            # run shell command inside guest AP
python3 tools/emu.py status              # list active sessions

# 3. Clean up when done (also auto-stops after --idle-timeout, default 30 min)
python3 tools/emu.py stop --name demo
```

### Raw AP + CP Co-Simulation (`tools/cosim.py`)

For fixed-duration boot/bring-up runs or full per-packet bridge/slot logging:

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

### Storage Cards (SD & CFexpress Type A)

Create a 32 GiB sparse exFAT card image (macOS):

```sh
./tools/make_card.sh inputs/card.img
```

Pass card images via environment variables to `run.sh` or `tools/cosim.py`:
- `SD1_IMG=<path>` — Slot 1 SD (`mmc1`, `0xF10D4000`, SPI 182, `IF_SD` index 2; enables `sd-slots=on`)
- `SD2_IMG=<path>` — Slot 2 SD (`mmc0`, `0xF10D2000`, SPI 180, `IF_SD` index 1; enables `sd-slots=on`)
- `CFX_IMG=<path>` — Slot 1 CFexpress Type A (`pcie_m0` NVMe with `x-msi-only=on`; enables `pcie-m0=on`)
- `PERSIST_CARDS=1` — write card changes back to the image instead of QEMU `snapshot=on`

### Standalone AP Boot

```sh
SMP=4 MACHINE_OPTS=",crypt-window-wait=on,pcie-link-gen3=on" ./run.sh 120 runs/ap-only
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
├── hw/
│   ├── arm/
│   │   ├── sony-a7m4.c          # Sony ILCE-7M4 AP machine, CXD90057 live models & board peripherals
│   │   └── sony-a7m4-cp.c       # Sony ILCE-7M4 CP machine, live MMU windows, keys, dials, ADC & I2C touch
│   └── misc/
│       ├── a7m4-bcm4339.c       # Broadcom BCM4339 SDIO Wi-Fi + SDHCI host (mmc2, 0xF10D8000)
│       └── a7m4-bcm4339.h       # BCM4339 SDIO device interface
├── patches/
│   ├── a6700-a7m4-hooks.patch        # Minimal hook points bridging upstream-a6700 to sony-a7m4*.c
│   ├── a7m4-cpgpe-cmf.patch          # CP GPE CMF command ring support
│   ├── a7m4-gpe-blit16-op01.patch    # AP GPE CME op 0x01 blend-mode dispatch
│   ├── qemu-a7m4-dw-i2c-stuck-timeout.patch # DesignWare I2C stuck-bus recovery registers
│   ├── qemu-a7m4-sdhci-acmd23.patch  # SDHCI v3/v4 Auto-CMD23, v4 32-bit blkcnt & event-driven crypt-wait
│   ├── qemu-a7m4-sdhci-read-pump.patch # Read-side crypt FIFO ADMA pump helper for SDHCI
│   ├── qemu-fx2-arm-cnt-no-bql.patch # Opt-in lock-free generic timer (x-cnt-no-bql) for MTTCG
│   ├── qemu-fx2-nvme-msi.patch       # Plain 64-bit MSI mode (x-msi-only) for QEMU NVMe
│   ├── qemu-fx2-pl330-mfifo.patch    # Per-channel PL330 MFIFO, O(1) tag_cnt, TRM DAR/CCR flush
│   ├── qemu-fx2-sd-1-ssr-speed.patch # SD Status speed class / UHS grade / video class (C10/U3/V30)
│   ├── qemu-fx2-sd-2-uhs-i.patch     # SD UHS-I (S18A, CMD11 1.8V switch, SDR50/SDR104, CMD23)
│   ├── qemu-fx2-sdhci-vmstate.patch  # Migrate SDHCI HOSTCTL2 across savevm/loadvm
│   ├── qemu-fx2-wfe-exclusive-yield.patch # Yield on WFE with exclusive monitor under RR TCG
│   ├── qemu-icount-div.patch         # QEMU core icount fix
│   └── qemu-rr-kick.patch            # QEMU core round-robin kick fix
├── tools/
│   ├── emu.py                   # Persistent AP+CP session CLI (boot once, interactive key/dial/touch + PNG shot)
│   ├── emu_lib.py               # Shared HMP, input dispatch, and stdlib PPM->PNG helpers
│   ├── cosim.py                 # Lockstep AP + CP co-simulation launcher
│   ├── osd_web.py               # Self-contained live OSD viewer & interactive control panel
│   ├── make_card.sh             # 32 GiB sparse exFAT SD/CFexpress card image builder (macOS)
│   ├── mk_appli.py              # Self-contained UDTRFIRM 0800_appli extractor
│   ├── mk_emmc.sh               # Sony 8246 eMMC image builder
│   ├── mk_cp_fixtures.py        # CP memory/loader fixture generator
│   ├── cp_run.sh                # Standalone CP launcher (sony-a7m4-cp)
│   ├── cp_log_trace.c           # A7 IV TCG trace plugin (AArch32/AArch64 + sig probes)
│   ├── gsh.py                   # Execute shell commands over guest console.sock
│   ├── hmp.py                   # Send commands to QEMU HMP monitor socket
│   ├── imdiff.sh                # Compare guest im.elf threads against camera reference
│   └── apcrash.py / cplog.py / sigs.py / slots.py  # Diagnostics & log inspection
└── upstream-a6700/              # Verbatim AlphaPrism-dev/emulators sony-a6700 base (main 397cf29)
```

---

## Roadmap & Milestones

Status legend: ✅ done · ⚠️ partial / worked around · ⬜ open

- **M1: Stock firmware boots to `im.elf` without crashing** ✅
  - Real `/setting` and `SMP=4` resolve the duplicate `osal_ulogio` proc node and `dmm.ko` BUG; MWF fixed-area handoff works; event-driven `crypt-window-wait=on` keeps encrypted eMMC writes intact without ADMA timeouts.
- **M2: Multi-core AP + AV-CAM + CP co-simulation runs to UI** ✅
  - 4-core AP (`SMP=4`), hardware timer interrupts, `av-cam` (LIRO), and TOPPERS CP (`cpapp-b.bin`) linked over PCIe reach the shooting screen (`rep_shooting -> scr0132_0002`) with 202 `im.elf` threads and stay up without crashing.
- **M3: AP OSD rendering & live viewer** ✅
  - Live AP-side GPE OSD framebuffer scanout and browser viewer (`tools/osd_web.py`).
- **M4: Controls & interactive UI** ✅
  - AP & CP buttons (`qom-set /machine key <name> press|release`), front/rear dials & control wheel (`jog`), Still/Movie/S&Q collar & mode dial (`adc`), FocalTech I2C touch screen (`0x20` / `INTID 0x134`), and web control panel (`tools/osd_web.py`).
- **M5: Storage & persistent settings** ✅
  - Dual UHS-I / SSR SD slots (`sd-slots=on`, `SDR104` with SDHCI Auto-CMD23) and CFexpress Type A DesignWare PCIe RC + Synopsys PHY wrapper + MSI + Hotplug (`pcie-m0=on` + NVMe Gen3 x1 + `GPIO 17.20`) mount cleanly via the CP Front sub-MCU SIO5 peer (`cp-camv-sync=on,cp-sio-xfer=on,cp-sio-peer-bonobo=on`), with `crypt-window-wait=on` preserving `/setting/Backup.bin`.
- **M6: Camera sensor input & CP live view display compositing** ⬜ *(long-term)*
  - Virtual camera sensor / ISP frame input so live view monitoring becomes active on CP.
  - CP-side display output pipeline (LCD & EVF timing/video plane) with the AP OSD alpha overlay composited on top of the CP video plane, matching real hardware architecture.
- **M7: Offline CFW validation** ⬜ *(long-term)*
  - End-to-end updater flow (`nflasha1` updater kernel writing FDAT and rebooting into the updated system).

---

## Known Limitations & Stand-ins

To keep reverse-engineering evidence transparent, temporary stand-ins in the C models are marked with `LOOKAHEAD` comments:

- **No live view / camera input**: Only the AP OSD alpha plane is rendered; the background behind OSD elements is blank because CP live view and camera sensor input are not yet modelled (M6).
- **Mode dial positions**: `adc 1 4 0x80` + `adc 1 5 0x3ff` (with collar on photo) selects Intelligent Auto; remaining mode-dial ADC bands are not yet mapped.
- **Touch calibration stand-in**: VGA touch calibration multipliers (`0x1484D3E` / `0x1484D46`, from Backup `0x7B0018`/`19`) are injected on the first touch because that Backup block is not yet populated in the CP fixture.
- **WLAN radio transport**: `sdio-host=on` models the Broadcom BCM4339 SDIO Wi-Fi controller (`0xF10D8000`, SPI 178) so `bcmdhd.ko` and `libWlanResource` probe cleanly with `ULOGIO_FLTA=0`, without an external virtual Wi-Fi peer/AP bridge yet.

---

## License & Credits

- Machine C sources (`hw/arm/sony-a7m4.c`, `hw/arm/sony-a7m4-cp.c`, and `upstream-a6700/hw/arm/*.c`) are licensed under **GPL-2.0-or-later** (see [`LICENSE`](LICENSE)).
- Based on the `sony-a6700` research machine from [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) (`main` commit `397cf29`, with CXD90057 live hardware models aligned with [`AlphaPrism-dev/emulators#9`](https://github.com/AlphaPrism-dev/emulators/pull/9)), and SD UHS-I/SSR, CFexpress PCIe/NVMe MSI, PL330 MFIFO, and TCG patches ported from `qemu-fx2` ([`AlphaPrism-dev/emulators#8`](https://github.com/AlphaPrism-dev/emulators/pull/8)).
