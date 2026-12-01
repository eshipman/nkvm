#!/usr/bin/env python3
"""End-to-end tests for nkvm without real hardware: FIFOs stand in for
/dev/input/event* and shim.so (LD_PRELOAD) stands in for /dev/uinput.
Run with `make check` (x86_64/aarch64)."""
import struct, sys, time, os, subprocess, socket, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
N = os.path.join(HERE, "..", "nkvm"); SHIM = os.path.join(HERE, "shim.so"); D = tempfile.mkdtemp()
IE = struct.Struct("qqHHi")  # x86_64 struct input_event
EV_SYN, EV_KEY, EV_REL, EV_ABS, EV_MSC = 0, 1, 2, 3, 4
def ie(t, c, v, ts=0.0): return IE.pack(int(ts), int((ts % 1) * 1e6), t, c, v)
def read_ie(path):
    b = open(path, "rb").read(); return [IE.unpack_from(b, i)[2:] for i in range(0, len(b), IE.size)]
def read_stream(b):
    assert b[:4] == b"NKV1", b[:4]; out = []
    for i in range(4, len(b), 12):
        ms, tc, v = struct.unpack(">IIi", b[i:i+12]); out.append((ms, tc >> 16, tc & 0xffff, v))
    return out
def free_port():
    s = socket.socket(); s.bind(("", 0)); p = s.getsockname()[1]; s.close(); return str(p)
ok = True
def check(name, cond):
    global ok; ok &= bool(cond); print(("PASS " if cond else "FAIL ") + name)

# 1. capture -> record file, via a FIFO standing in for an evdev device
fifo = D + "/ev.fifo"; rec = D + "/rec.nkvm"
os.mkfifo(fifo)
p = subprocess.Popen([N, "record", rec, "-d", fifo], stderr=subprocess.PIPE)
w = open(fifo, "wb", buffering=0)
seq = [ie(EV_KEY, 30, 1, 1.0), ie(EV_SYN, 0, 0, 1.0),            # 'a' before toggle: dropped
       ie(EV_KEY, 70, 1, 2.0), ie(EV_KEY, 70, 0, 2.0),            # hotkey -> ON
       ie(EV_MSC, 4, 123, 3.0),                                   # MSC: dropped
       ie(EV_KEY, 29, 1, 3.0), ie(EV_SYN, 0, 0, 3.0),             # ctrl down
       ie(EV_KEY, 29, 2, 3.1),                                    # autorepeat: dropped
       ie(EV_REL, 0, 5, 3.25), ie(EV_REL, 1, -3, 3.25), ie(EV_SYN, 0, 0, 3.25),
       ie(EV_KEY, 272, 1, 3.5), ie(EV_SYN, 0, 0, 3.5),            # left button down
       ie(EV_ABS, 0, 100, 3.6), ie(EV_KEY, 330, 1, 3.6), ie(EV_ABS, 0, 100, 3.6),  # touch start
       ie(EV_ABS, 0, 110, 3.7), ie(EV_ABS, 1, 50, 3.7), ie(EV_ABS, 1, 47, 3.7), ie(EV_SYN, 0, 0, 3.7),
       ie(EV_KEY, 70, 1, 4.0), ie(EV_KEY, 70, 0, 4.0)]            # hotkey -> off: releases held keys
for s in seq: w.write(s); time.sleep(0.01)
time.sleep(0.2); p.terminate(); p.wait(); w.close()
got = read_stream(open(rec, "rb").read())
want = [(0,1,29,1),(0,0,0,0),(250,2,0,5),(0,2,1,-3),(0,0,0,0),(250,1,272,1),(0,0,0,0),
        (100,1,330,1),(100,2,0,10),(0,2,1,-3),(0,0,0,0),
        (0,1,29,0),(0,1,272,0),(0,1,330,0),(0,0,0,0)]
check("capture filters, translates, times and releases", got == want)
if got != want: print(got)

# 2. play FILE HOST -> nc-like listener, with -r tee; paced
port = free_port(); srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", int(port))); srv.listen(1)
t0 = time.time(); tee = D + "/tee.nkvm"
p = subprocess.Popen([N, "-p", port, "-r", tee, "play", rec, "localhost"])
c, _ = srv.accept(); data = b""
while chunk := c.recv(4096): data += chunk
p.wait(); el = time.time() - t0
check("play over network by host name", read_stream(data)[:len(want)] == want and p.returncode == 0)
check("play honours delays (~0.7s, got %.2fs)" % el, 0.65 < el < 1.5)
check("-r tee copy matches network copy", open(tee, "rb").read() == data)

# 3. full pipeline: capture -> send -> serve (fake uinput) ; disconnect releases keys
port = free_port(); uo = D + "/uinput.out"
env = dict(os.environ, LD_PRELOAD=SHIM, UINPUT_OUT=uo)
srvp = subprocess.Popen([N, "serve", "-p", port], env=env, stderr=subprocess.PIPE); time.sleep(0.3)
snd = subprocess.Popen([N, "send", "127.0.0.1", "-p", port, "-d", fifo], stderr=subprocess.PIPE)
w = open(fifo, "wb", buffering=0)
for s in [ie(EV_KEY,70,1), ie(EV_KEY,70,0), ie(EV_KEY,42,1), ie(EV_SYN,0,0), ie(EV_KEY,30,1), ie(EV_SYN,0,0), ie(EV_KEY,30,0), ie(EV_SYN,0,0)]:
    w.write(s); time.sleep(0.01)
time.sleep(0.3); snd.kill(); snd.wait(); time.sleep(0.3)   # shift still held when sender dies
srvp.terminate(); srvp.wait(); w.close()
got = read_ie(uo)
want3 = [(1,42,1),(0,0,0),(1,30,1),(0,0,0),(1,30,0),(0,0,0),(1,42,0),(0,0,0)]
check("send -> serve injects, and releases shift on disconnect", got == want3)
if got != want3: print(got)
err = srvp.stderr.read().decode(); check("serve logs client address", "client 127.0.0.1" in err)

# 4. play locally into (fake) uinput from stdin; bad stream rejected
r = subprocess.run([N, "play", "-"], input=open(rec, "rb").read(), env=env)
check("play - (stdin) into uinput", r.returncode == 0 and read_ie(uo)[:2] == [(1,29,1),(0,0,0)])
r = subprocess.run([N, "play", "-"], input=b"garbage", env=env, capture_output=True)
check("rejects non-nkvm stream", r.returncode == 1 and b"not an nkvm stream" in r.stderr)
r = subprocess.run([N, "send", "no-such-host.invalid"], capture_output=True)
check("unknown host reported", r.returncode == 1 and b"no-such-host.invalid" in r.stderr)

# 5. live pipe through play (e.g. over ssh) must not add the recorded delays again
srv = socket.socket(); srv.bind(("127.0.0.1", 0)); srv.listen(1); port = str(srv.getsockname()[1])
p = subprocess.Popen(f"{N} record - -d {fifo} | {N} -p {port} play - localhost", shell=True, stderr=subprocess.DEVNULL, start_new_session=True)
w = open(fifo, "wb", buffering=0)
w.write(ie(EV_KEY, 70, 1) + ie(EV_KEY, 70, 0)); c, _ = srv.accept(); c.recv(4)
times = []
for i in range(4):
    w.write(ie(EV_KEY, 30, i % 2 == 0, 10 + i * 0.3) + ie(EV_SYN, 0, 0, 10 + i * 0.3))
    c.recv(24); times.append(time.time()); time.sleep(0.3)
gaps = [b - a for a, b in zip(times, times[1:])]
check("live pipe adds no delay", all(g < 0.4 for g in gaps))
w.close(); c.close()  # closing the last device must end the whole pipeline
try: p.wait(timeout=3)
except subprocess.TimeoutExpired: os.killpg(p.pid, 9)
check("capture exits when its devices are gone", p.returncode is not None and p.returncode >= 0)
os.remove(fifo); sys.exit(0 if ok else 1)
