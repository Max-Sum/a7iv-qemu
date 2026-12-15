#!/usr/bin/env python3
"""AP (sony-a7m4) + CP (sony-a7m4-cp) co-simulation over the AlphaPrism cp-link bridge.

usage: tools/cosim.py <seconds> <outdir>
  env AP_OPTS: extra AP machine options (",k=v"); CP_OPTS: extra CP machine options ("k=v,...")
The AP runs from run.sh (outdir/ap), the CP from tools/cp_run.sh (outdir/cp); both listen
on a unix socket and this script bridges them with prism-research's BridgeSession.
"""
import os, socket, subprocess, sys, time, json
from pathlib import Path
HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / "third_party/prism-research"))
import tools.research.a6700_link_harness as H  # noqa: E402
from tools.research.a6700_link_harness import BridgeSession  # noqa: E402


def _forward_all(source, body, pending_reads=(), pending_cp_reads=()):
    """cp-link-generic: the A7 IV ring geometry is not the a6700 allow-list; forward as-is."""
    kind = getattr(getattr(body, "frame_type", None), "name", type(body).__name__)
    if SLOTS is not None and kind == "WRITE":
        for part in body.parts:
            if len(part.data) == 64:
                SLOTS.write(f"{time.monotonic():.3f} {source} {part.pa:#x} {part.data.hex()}\n")
    if SLOTS is not None and kind == "READ_REQ":
        SLOTS.write(f"{time.monotonic():.3f} {source} RREQ {body.request_id} {body.pa:#x} {body.length}\n")
    if SLOTS is not None and kind == "READ_RESP":
        SLOTS.write(f"{time.monotonic():.3f} {source} RRESP {body.request_id} {body.data[:256].hex()}\n")
    return H.RouteDecision("forward", kind, source, "cp" if source == "ap" else "ap",
                           "a7m4 generic link: forwarded unchanged")


H.classify_route = _forward_all

# The stock relay writes with a blocking sendall: when one machine is busy sending (its
# endpoint stops reading while its own tx backlog is full) both sides wedge.  Each socket
# gets a writer thread with an unbounded queue, so reading never waits on writing.
import queue as _queue, threading as _threading


def _async_sendall(self, data):
    w = getattr(self, "_wq", None)
    if w is None:
        if not self.streaming:
            return self.sock.sendall(data)
        w = self._wq = _queue.Queue()

        def _run(sock=self.sock, q=w):
            while True:
                b = q.get()
                if b is None:
                    return
                try:
                    sock.sendall(b)
                except OSError:
                    return
        _threading.Thread(target=_run, daemon=True).start()
    w.put(bytes(data))


H.FrameReader.sendall = _async_sendall
SLOTS = None

secs, out = float(sys.argv[1]), Path(sys.argv[2]).resolve()
(out / "ap").mkdir(parents=True, exist_ok=True); (out / "cp").mkdir(parents=True, exist_ok=True)
sock_dir = Path("/tmp") / f"a7cosim-{os.getpid()}"; sock_dir.mkdir(exist_ok=True)
ap_sock, cp_sock = sock_dir / "ap.sock", sock_dir / "cp.sock"
log = open(out / "bridge.log", "w")
SLOTS = open(out / "slots.log", "w", buffering=1)
def say(m):
    log.write(f"{time.monotonic():.3f} {m}\n"); log.flush()

LOCK = os.environ.get("LOCKSTEP")          # quantum in ns: AP and CP advance in lockstep
ap_qmp, cp_qmp = sock_dir / "ap-qmp.sock", sock_dir / "cp-qmp.sock"
ap_env = dict(os.environ, SMP=os.environ.get("SMP", "4"),
              MACHINE_OPTS=",crypt-window-wait=off,pcie-link-gen3=on,gpio-model=on,cp-stub=on,"
                           "pcie-ep=on,pciedma=on,cp-link=chl,cp-link-generic=on,dw-i2c=on" + os.environ.get("AP_OPTS", "")
                           + (f",timebase-quantum-ns={LOCK}" if LOCK else ""),
              QEMU_EXTRA=f"-chardev socket,id=chl,path={ap_sock},server=on,wait=off,telnet=off " + os.environ.get("AP_QEMU_EXTRA", "")
                         + (f" -qmp unix:{ap_qmp},server=on,wait=off" if LOCK else ""))
cp_env = dict(os.environ, QEMU_EXTRA=f"-chardev socket,id=chl_2,path={cp_sock},server=on,wait=off,telnet=off " + os.environ.get("CP_QEMU_EXTRA", "")
              + (f" -icount {os.environ.get('ICOUNT_SHIFT', 'shift=1')},sleep=off -qmp unix:{cp_qmp},server=on,wait=off" if LOCK else ""))
cp_extra = "cp-link=chl_2,cp-link-generic=on,cp-keys=on" + (f",timebase-quantum-ns={LOCK}" if LOCK else "") + ("," + os.environ["CP_OPTS"] if os.environ.get("CP_OPTS") else "")
ap = subprocess.Popen([str(HERE / "run.sh"), str(int(secs) + 5), str(out / "ap")], env=ap_env)
cp = subprocess.Popen([str(HERE / "tools/cp_run.sh"), str(int(secs) + 5), str(out / "cp"), cp_extra], env=cp_env)

def connect(p):
    for _ in range(200):
        try:
            s = socket.socket(socket.AF_UNIX); s.connect(str(p)); return s
        except OSError:
            time.sleep(0.1)
    raise SystemExit(f"no socket {p}")
a, c = connect(ap_sock), connect(cp_sock)
say("both sockets connected")
clock = None
if LOCK:
    from tools.research import a6700_timebase as tbase
    clock = tbase.LockstepClock(tbase.QmpClient(str(ap_qmp), "ap-qmp"),
                                tbase.QmpClient(str(cp_qmp), "cp-qmp"), int(LOCK), say)
    clock.connect(time.monotonic() + 60)
    say("lockstep clock connected")
sess = BridgeSession(a, c, time.monotonic() + secs, say, clock)
if clock is not None:
    clock.delivery = sess.link_expect
summary = sess.run()
json.dump(summary, open(out / "bridge.json", "w"), indent=1, default=str)
say(f"bridge ended: error={summary.get('error')} closed_by={summary.get('closed_by')}")
print("bridge:", summary.get("error"), summary.get("closed_by"), flush=True)
for p in (ap, cp):
    p.wait()
