#!/bin/sh
# Build qemu-system-aarch64 with upstream sony-a6700 and the A7 IV machines
# (sony-a7m4 AP + sony-a7m4-cp CP).
# usage: build.sh            (uses third_party/qemu-11.1.4, builds in its build/)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="${QEMU_SRC:-$HERE/third_party/qemu-11.1.4}"
[ -f "$SRC/hw/arm/virt.c" ] || { echo "QEMU 11.1.4 source missing at $SRC (see README)" >&2; exit 2; }
sh "$HERE/upstream-a6700/install_machine.sh" "$SRC"
cp "$HERE/hw/arm/sony-a7m4.c" "$SRC/hw/arm/sony-a7m4.c"
cp "$HERE/hw/arm/sony-a7m4-cp.c" "$SRC/hw/arm/sony-a7m4-cp.c"
python3 - "$SRC/hw/arm/meson.build" "$SRC/hw/arm/Kconfig" <<'PY'
import sys

# sony-a7m4.c and sony-a7m4-cp.c are included at the end of sony-a6700*.c via
# patches/a6700-a7m4-hooks.patch; strip any legacy standalone meson entry.
mb = sys.argv[1]
t = open(mb).read()
legacy = "specific_ss.add(when: ['CONFIG_SONY_A6700', 'TARGET_AARCH64'], if_true: files('sony-a7m4.c'))\n"
if legacy in t:
    open(mb, "w").write(t.replace(legacy, ""))

# Enable DesignWare I2C for A7 IV i2c0/i2c1 and CP touch controller.
kc = sys.argv[2]
kt = open(kc).read()
anchor = "    select SD\n"
want = "    select SD\n    select DESIGNWARE_I2C\n"
if "select DESIGNWARE_I2C" not in kt and anchor in kt:
    open(kc, "w").write(kt.replace(anchor, want, 1))
PY
for p in "$HERE"/patches/*.patch; do
  (cd "$SRC" && patch -p1 -N --dry-run -s < "$p" >/dev/null 2>&1 && patch -p1 -N -s < "$p") || true
done
mkdir -p "$SRC/build" && cd "$SRC/build"
[ -f build.ninja ] || ../configure --target-list=aarch64-softmmu --disable-docs --disable-user \
  --disable-tools --disable-guest-agent --disable-gtk --disable-sdl --disable-vnc --disable-opengl \
  --disable-curses --disable-werror --disable-pvg --enable-plugins
ninja -j"$(sysctl -n hw.ncpu 2>/dev/null || nproc)" qemu-system-aarch64
echo "QBIN=$SRC/build/qemu-system-aarch64"
