"""Run synthetic KWin sessions only under scripts/lab.sh. Never contact a login bus."""
import json
import os
import random
import subprocess as sp
import sys
import time
from pathlib import Path

HOME = Path(os.environ["WR_PRIVATE"])
assert HOME == Path.home() and Path(os.environ["XDG_RUNTIME_DIR"]) == HOME / "runtime"
assert "DISPLAY" not in os.environ and "WAYLAND_DISPLAY" not in os.environ
BUILD = Path("builddir").absolute()
SERVICE = "org.kde.WorkspaceRestore"
KW = "org.kde.KWin"
CONFIG = HOME / ".config"
CONFIG.mkdir()
(CONFIG / "WorkspaceRestore").mkdir()
(CONFIG / "WorkspaceRestore/Service.conf").write_text(
    "[General]\nHints=org.example.restorefixture\nAutomatic=true\nWaitMs=900\n")
(CONFIG / "kwinrc").write_text(
    "[Desktops]\nNumber=3\nName_1=A\nName_2=B\nName_3=C\n[Plugins]\nworkspacerestoreEnabled=true\n")
LOG = HOME / "compositor.log"


def bus(*args):
    """Invoke a method only on the private session. Propagate errors and bound each call."""
    return sp.check_output(["qdbus6", *args], timeout=3, text=True).strip()


def control(method):
    """Invoke a no-argument helper method, returning its textual response or raising on failure."""
    return bus(SERVICE, "/WorkspaceRestore", SERVICE+"1."+method)


def status():
    """Read the helper report on the driver thread. Malformed responses fail the run."""
    return json.loads(control("Status"))


def wait(test, seconds=5):
    """Poll a local predicate up to the deadline. Raise if the expected condition never occurs."""
    end = time.monotonic()+seconds
    while time.monotonic() < end:
        if test():
            return
        time.sleep(.06)
    raise TimeoutError(test)


def script(name, body):
    """Execute one synthetic test script inside virtual KWin. No persistent script is installed."""
    path = HOME / (name + ".js")
    path.write_text(body)
    idx = bus(KW, "/Scripting", "org.kde.kwin.Scripting.loadScript", str(path), name)
    bus(KW, "/Scripting/Script"+idx, "org.kde.kwin.Script.run")


def stop(proc):
    """Stop one owned child on the driver thread, escalating only for a stuck virtual process."""
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(3)
        except sp.TimeoutExpired:
            proc.kill()
            proc.wait()


# This independent oracle uses the labeled surfaces, never the helper's assignment table.
ORACLE = """
for (const w of workspace.windowList()) {
    if (!w.captionNormal.startsWith("Synthetic-")) continue;
    const n = Number(w.captionNormal.split("-")[1]);
    const d = workspace.desktops[n % 3];
    const x = 80 + (n % 4) * 830, y = 60 + Math.floor(n / 4) * 360;
    if (SEED) {
        w.desktops = [d];
        w.frameGeometry = {x:x, y:y, width:500, height:356};
    } else {
        const g = w.frameGeometry;
        const ok = w.desktops.length === 1 && w.desktops[0].id === d.id &&
          Math.abs(g.x-x)<=2 && Math.abs(g.y-y)<=2 &&
          Math.abs(g.x+g.width-x-500)<=2 && Math.abs(g.y+g.height-y-356)<=2;
        print("ORACLE", n, ok ? "PASS" : "FAIL", g.x, g.y, g.width, g.height);
    }
}
"""


def session(order, seed=False):
    """Create a separate compositor and helper. Require a correlated inventory and independent placement evidence."""
    procs = []
    try:
        with LOG.open("w") as out:
            procs.append(sp.Popen([BUILD/"workspace-restore-service"], stdout=out, stderr=out))
            wait(lambda: SERVICE in bus())
            procs.append(sp.Popen(["kwin_wayland","--virtual","--width","5120","--height","1440",
                                   "--socket","wr-test"], stdout=out, stderr=out))
            wait(lambda: status()["configured"])
            env = dict(os.environ, WAYLAND_DISPLAY="wr-test", QT_QPA_PLATFORM="wayland")
            if not seed:
                env["LATE"] = "1"
            procs.append(sp.Popen([BUILD/"fixture", *map(str, order)], env=env, stdout=out, stderr=out))
            wait(lambda: len(status()["windows"])==len(order))
            if seed:
                script("seed", "const SEED=true;"+ORACLE)
                wait(lambda: len({tuple(w["desktops"]) for w in status()["windows"].values()})==3)
                time.sleep(.3)
                assert control("SaveNow")=="true"
            else:
                wait(lambda: all(w["reason"]=="placement verified" for w in status()["windows"].values()))
            script("verify", "const SEED=false;"+ORACLE)
            wait(lambda: LOG.read_text().count("ORACLE")>=len(order))
            lines = [line.split("ORACLE ")[1].split() for line in LOG.read_text().splitlines() if "ORACLE " in line]
            assert sorted(int(line[0]) for line in lines)==sorted(order)
            assert all(line[1]=="PASS" for line in lines), lines
            assert not status()["error"]
            print("seed" if seed else "restore", order, "verified", len(lines))
    except Exception:
        print(LOG.read_text()[-2000:])
        if SERVICE in bus():
            print(control("Status")[:1700])
        raise
    finally:
        for p in reversed(procs):
            stop(p)
        wait(lambda: KW not in bus() and SERVICE not in bus())


count = int(sys.argv[1])
assert 1 <= count <= 100
labels = list(range(10))
session(labels, seed=True)
rng = random.Random(42)
for cycle in range(count):
    if cycle==0:
        labels.reverse()
    else:
        rng.shuffle(labels)
    session(labels)
