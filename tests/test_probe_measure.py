"""f54-most-probe round-14 modes against a fake HUD (make probe-measure-test)."""
import os, socket, subprocess, tempfile

d = tempfile.mkdtemp()
sock = socket.socket(socket.AF_UNIX)
sock.bind(os.path.join(d, "s"))
env = dict(os.environ, ENTRYEVO_VMOST_SOCK=os.path.join(d, "s"),
           ENTRYEVO_VMOST_LIB="./build/libfake_hud_vmostclient.so")


def run(*args, rc=0, **extra):
    p = subprocess.run(["./build/f54-most-probe-host", *args], env=dict(env, **extra),
                       capture_output=True, text=True, timeout=120)
    assert p.returncode == rc, (args, p.returncode, p.stdout, p.stderr)
    return p.stdout


out = run("registry")
assert "FBlock=0x82 Inst=0x00  HUDTerminal" in out and "FBlock=0x05" in out, out
assert "fkt=0xc01" not in out and "no answer" not in out, out
assert "fkt=0xc01" in run("registry", "hud")

out = run("vehicle", "2")
assert "0xcd0 EngineSpeed2" in out and "notified status=5" in out, out
# silent functions are polled; our Get echoes and repeats do not fake a notification
assert "polling with Get 0x228 GearBox" in out and "0x228 GearBox" in out, out
assert "polled   status=" in out, out

out = run("timing", "20")
for what in ("PICTURE 100 ms gap", "PICTURE no gap", "TEXT (gear digit) no gap"):
    assert what + ": 20 sent, 20 answered" in out, out
# every call of a batch is answered before it counts as acked (handle match, not just function)
line = [l for l in out.splitlines() if "PICTURE no gap #09" in l][0]
assert "calls=16" in line and "answers=16" in line and "ack=  -1" not in line, line
assert "Clearing the HUD" in out, out

# A HUD that never acks single calls: RxComplete still times the batch.
out = run("timing", "8", FAKE_HUD_NO_ACKS="1")
assert "PICTURE no gap: 8 sent, 8 answered" in out and "ack=  -1" in out, out

out = run("palette", "1")
assert out.count("calls=14 answers=14") == 4, out
assert "COL 12 13 14 15" in out and "REFUSED" not in out, out

# A refused colour is reported on ITS page, stops the run, and the HUD is still cleared.
out = run("palette", "1", rc=3, FAKE_HUD_REFUSE_COLOUR="9")
assert "COL 8 9 10 11" in out and "REFUSED" in out and "COL 12" not in out, out
assert [l for l in out.splitlines() if "COL 8 9" in l][0].endswith("REFUSED"), out
assert "Clearing the HUD" in out, out

assert "clear:" in run("clear")
out = run("palette-wide", "1", rc=3, FAKE_HUD_REFUSE_COLOUR="200")   # 192-207 is page 12
assert out.count("calls=38 answers=38") == 15 and out.count("REFUSED") == 1 and "COL 240-255" in out, out
out = run("ruler", "1")
assert "calls=29 answers=29" in out and "REFUSED" not in out and "Clearing the HUD" in out, out
print("probe measure modes OK")
