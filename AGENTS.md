# Agent Instructions — a7iv-qemu

## Hard Rule: Boot Once, Operate Interactively (`tools/emu.py`)

**Cold booting AP+CP co-simulation to OSD takes ~60–90 seconds wall time under lockstep.**

- **NEVER** write one-shot scripts that boot `tools/cosim.py`, send a hardcoded sequence of HMP keys, dump a screenshot, and exit — and **NEVER** reboot QEMU just to try different button presses or inspect another menu page.
- **ALWAYS** use the persistent session CLI [`tools/emu.py`](tools/emu.py) so QEMU boots **once** and stays alive while you press keys, turn dials, tap touch coordinates, and inspect PNG screenshots in 1–2 second turns.
- **ONLY** restart (`emu.py start --restart`) when you have rebuilt or modified the firmware inputs (`emmc.img`, `cpapp-b.bin`, `vmlinux.bin`, etc.) or need different machine flags.

## Standard Verification Loop

1. **Check for an already-running session first**:
   ```sh
   python3 tools/emu.py status
   ```
   Reuse an existing session if its `inputs_dir` matches what you are verifying.

2. **Start once and wait for OSD ready** (idempotent: reuses same-name session with identical inputs):
   ```sh
   python3 tools/emu.py start --name verify --inputs /path/to/inputs
   ```
   - Automatically enables `LOCKSTEP=2000000`, `sdio-host=on`, `display-scanout=on`, `KEEP_ON_CRASH=1`, quiet bridge logs, and `cp front idle`.
   - Waits until `scr0132`/OSD is rendered, saves `boot_ready.png`, and stays alive in the background (default idle auto-stop: 30 min).
   - Optional flags: `--fast` (AP 4-thread MTTCG and CP `icount shift=1` with `cp-rr-slice-ns=2000000`, 44 to 48 s cold boot), `--sd1`, `--sd2`, `--cfx`, `--ap-opts`, `--cp-opts`, `--web-port 8765`, `--restart`.

3. **Interact step-by-step and view the returned PNG** (1 to 2 seconds per turn):
   ```sh
   python3 tools/emu.py key MENU            # open main menu directly from shooting preview
   python3 tools/emu.py key PLAY            # auto-captures PNG and prints path and screen name
   python3 tools/emu.py key DOWN DOWN OK    # send a sequence, capture PNG after final key
   python3 tools/emu.py dial FRONT+ 2       # FRONT+/-, REAR+/-, WHEEL+/-
   python3 tools/emu.py touch 360 240       # 0..719 x 0..479 controller coordinates
   python3 tools/emu.py adc 1 4 0x80        # CP pbl_adc (mode dial / Still-Movie-S&Q collar)
   python3 tools/emu.py shot /tmp/out.png   # grab PNG without sending input
   python3 tools/emu.py screens             # show AP uart0.log 'open screen:' transitions
   python3 tools/emu.py gsh "ps"            # run shell command inside AP guest
   ```
   - Every `key` / `dial` / `touch` / `adc` command automatically waits for the OSD frame to change (`--wait-change 2.5`) and writes a PNG (skip with `--no-shot`, or specify `--shot /path/to/out.png`).
   - Read the printed PNG path after each step before deciding the next button press — do not guess long blind key sequences.

4. **Stop cleanly when all verification is finished**:
   ```sh
   python3 tools/emu.py stop --name verify
   ```

## Important Emulator Notes

- **Opening Main Menu**: `MENU` opens the main menu directly from the shooting screen (`scr0132`) as well as from playback (`PLAY`).
- **Available keys**:
  - AP: `OK` (`ENTER`), `UP`, `DOWN`, `LEFT`, `RIGHT`, `C1`, `MS_UP`, `MS_DOWN`, `MS_LEFT`, `MS_RIGHT`, `MS_PUSH`
  - CP: `MENU`, `PLAY`, `FN`, `REC`, `C2`, `C3`, `C4`
- **When to use `tools/cosim.py` directly**: Only when debugging the boot path itself, PCIe DMA / CP-link bring-up, or capturing full per-packet `bridge.log` + `slots.log` (or pass `--full-logs` to `emu.py start`).
- **No Sony firmware or dumps in Git**: Keep all firmware binaries under `inputs/` and outputs under `runs/` (both git-ignored).
