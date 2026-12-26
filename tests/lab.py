"""Run synthetic KWin sessions only under scripts/lab.sh. Never contact a login bus."""
import json
import os
import random
import sqlite3
import statistics
import math
import subprocess as sp
import sys
import time
from pathlib import Path

HOME = Path(os.environ["WR_PRIVATE"])
assert HOME == Path.home() and Path(os.environ["XDG_RUNTIME_DIR"]) == HOME / "runtime"
assert "DISPLAY" not in os.environ and "WAYLAND_DISPLAY" not in os.environ
BUILD = Path("builddir").absolute()
HELPER = "/usr/libexec/kworkspacerecall/kworkspacerecall-service"
PLUGINS = Path(sp.check_output(["qtpaths6", "--plugin-dir"], text=True).strip())
assert "QT_PLUGIN_PATH" not in os.environ
if os.environ.get("WR_CONFLICT"):
    # Emulate a later provider replacing the entire variable with an unrelated directory.
    foreign = HOME / "unrelated plugins"
    foreign.mkdir()
    os.environ["QT_PLUGIN_PATH"] = str(foreign)
print("Testing packaged discovery with", "a foreign path" if os.getenv("WR_CONFLICT") else "no path override")
SERVICE = "org.kde.KWorkspaceRecall"
KW = "org.kde.KWin"
CONFIG = HOME / ".config"
CONFIG.mkdir()
(CONFIG / "KWorkspaceRecall").mkdir()
TILE_TEST = bool(os.environ.get("WR_TILES"))
(CONFIG / "KWorkspaceRecall/Service.conf").write_text(
    "[General]\nHints=org.example.restorefixture\n"
    + ("WaitMs=5000\n" if TILE_TEST else "WaitMs=900\n"))
(CONFIG / "kwinrc").write_text(
    "[Desktops]\nNumber=3\nName_1=A\nName_2=B\nName_3=C\n[Plugins]\nkworkspacerecallEnabled=true\n")
durations = []
LOG = HOME / "compositor.log"
PEER = os.environ.get("WR_PEER_ID")
if PEER:
    if not PEER.isidentifier() or PEER == "kworkspacerecall":
        raise ValueError("Expected a distinct, simple peer plugin ID")
    # The test profile is disposable. No installed plugin's configuration is edited.
    with (CONFIG / "kwinrc").open("a") as config:
        config.write(f"{PEER}Enabled=true\n")


def bus(*args):
    """Invoke a method only on the private session. Propagate errors and bound each call."""
    return sp.check_output(["qdbus6", *args], timeout=3, text=True).strip()


def confirm_owner(server):
    """Require the actor on the private bus to be the exact virtual process that the harness started."""
    pid = bus("org.freedesktop.DBus","/org/freedesktop/DBus",
              "org.freedesktop.DBus.GetConnectionUnixProcessID",KW)
    if server.poll() is not None or int(pid)!=server.pid:
        raise RuntimeError("refusing an unexpected compositor")


def control(method,*args):
    """Invoke a helper method, returning its textual response or raising on failure."""
    return bus(SERVICE, "/KWorkspaceRecall", SERVICE+"1."+method,*args)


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


def mapped(child, relative):
    """Read one private child's mappings. Return whether Qt mapped relative under the system root or raise on exit."""
    if child.poll() is not None:
        raise RuntimeError(f"Private process exited before loading {relative}")
    return str(PLUGINS / relative) in Path(f"/proc/{child.pid}/maps").read_text()


def check_settings():
    """Open the packaged launcher offscreen on the private bus. Stop it after verification or raise on failure."""
    child = sp.Popen(["/usr/bin/kworkspacerecall", "settings"], env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))
    try:
        wait(lambda: mapped(child, "plasma/kcms/systemsettings/kcm_kworkspacerecall.so"))
        print("Verified native System Settings module")
    finally:
        stop(child)


# This independent oracle uses the labeled surfaces, never the helper's assignment table.
ORACLE = """
for (const w of workspace.windowList()) {
    if (!w.captionNormal.startsWith("Synthetic-")) continue;
    const n = parseInt(w.captionNormal.split("-")[1], 10);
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
        print("ORACLE", n, ok ? "PASS" : "FAIL", g.x, g.y, g.width, g.height,
              w.desktops.length === 1 && w.desktops[0].id===d.id ? "RIGHT":"WRONG");
    }
}
"""


def set_state(value):
    """Drive KWin 6.6.7's actual state mapping, exclusively on the synthetic bus."""
    bus(KW, "/Session", "org.kde.KWin.Session.setState", str(value))


def revisions():
    """Read only the private fixture's saved IDs and events in order, or propagate SQLite failure."""
    with sqlite3.connect(HOME/".local/state/kworkspacerecall/history.db") as db:
        return db.execute("SELECT id, reason FROM revisions ORDER BY id").fetchall()


def check_freeze():
    """Capture a background edit during playback, cancel one save and test the final quitting state."""
    script("movie", """
    for (const w of workspace.windowList()) {
        if (w.captionNormal === "Synthetic-0") w.fullScreen = true;
    }""")
    wait(lambda: sum(bool(w["blocked"]) for w in status()["windows"].values()) == 1)
    script("edit", """
    for (const w of workspace.windowList()) {
        if (w.captionNormal === "Synthetic-1") w.frameGeometry={x:950,y:80,width:500,height:356};
    }""")
    wait(lambda: any(w["frame"][0]==950 for w in status()["windows"].values()))
    assert not revisions()
    set_state(0)
    wait(lambda: status()["frozen"])
    checkpoint = status()["last"]
    with sqlite3.connect(HOME/".local/state/kworkspacerecall/history.db") as db:
        data = db.execute("SELECT body FROM revisions WHERE promoted=1 AND id=?", (checkpoint,)).fetchone()[0]
        assert b"Synthetic-" not in data
        frames = [w["frame"] for w in json.loads(data)["windows"].values()]
        assert [80,60,500,356] in frames and [950,80,500,356] in frames
    set_state(2)
    wait(lambda: not status()["frozen"])
    assert not revisions() and not status()["last"]
    script("undo", """
    for (const w of workspace.windowList()) {
        if (w.captionNormal === "Synthetic-0") w.fullScreen = false;
        if (w.captionNormal === "Synthetic-1") w.frameGeometry={x:910,y:60,width:500,height:356};
    }""")
    wait(lambda: not any(w["blocked"] for w in status()["windows"].values()))
    wait(lambda: any(w["frame"][0]==910 for w in status()["windows"].values()))
    set_state(0)
    wait(lambda: status()["frozen"])
    final = status()["last"]
    assert final > checkpoint and revisions() == [(final, "exit")]
    # Simulate a client changing its geometry during shutdown, after the first session signal.
    script("teardown", """
    for (const w of workspace.windowList()) {
        if (w.captionNormal === "Synthetic-1") w.frameGeometry={x:1200,y:90,width:500,height:356};
    }""")
    time.sleep(.2)
    set_state(1)
    confirm=bus(KW,"/Session","org.kde.KWin.Session.closeWaylandWindows")
    assert confirm=="true" and len(status()["windows"])==10
    assert revisions() == [(final, "exit")]
    print("Idle, fullscreen, background edit, cancel, automatic exit save and teardown passed")


def tile_cycle(seed, launched):
    """Seed or replay eight private windows across three desktops. Return nothing or fail on lost tiles or bounds.

    Only the private compositor is scripted. The seed records actual visible edges, independent of
    the helper's floating restore geometry. During replay every desktop must survive two visits.
    """
    if not seed:
        wait(lambda: sum(t["claimed"] for t in status()["targets"].values()) == 8, 8)
        elapsed = time.monotonic() - launched
        print(f"Eight placement receipts in {elapsed:.2f}s")
        time.sleep(1.1)
        reasons = [w["reason"] for w in status()["windows"].values()]
        print("Initial results", reasons)
        # Before visiting other desktops, verify that a snapshot still records all eight tiles.
        before = revisions()
        set_state(0)
        wait(lambda: status()["frozen"])
        assert status()["last"] > status()["source"]
        with sqlite3.connect(HOME / ".local/state/kworkspacerecall/history.db") as db:
            latest = db.execute("SELECT body FROM revisions ORDER BY id DESC LIMIT 1").fetchone()[0]
            windows = json.loads(latest)["windows"]
            pending_tiles = sum(w["tile"][2] > 0 for w in windows.values())
        set_state(2)
        wait(lambda: not status()["frozen"])
        assert revisions() == before
    path = HOME / "tile-oracle.json"
    frames = {} if seed else json.loads(path.read_text())
    for visit, index in enumerate([1, 2, 0] * (1 if seed else 2)):
        script(f"visit-{visit}", f"workspace.currentDesktop = workspace.desktops[{index}];")
        time.sleep(.28)
        if seed:
            script(f"arrange-{visit}", """
                for (const w of workspace.windowList()) {
                    if (!w.captionNormal.startsWith("Synthetic-")) continue;
                    const n = Number(w.captionNormal.split("-")[1]);
                    if (n % 3 !== INDEX) continue;
                    const desktop = workspace.desktops[INDEX];
                    w.desktops = [desktop];
                    workspace.rootTile(w.output, desktop).tiles[Math.floor(n/3)].manage(w);
                }""".replace("INDEX", str(index)))
            time.sleep(.4)
        tag = f"BOUNDS-{visit} "
        script(f"measure-{visit}", """
            for (const w of workspace.windowList()) {
                if (!w.captionNormal.startsWith("Synthetic-")) continue;
                const n = Number(w.captionNormal.split("-")[1]);
                if (n % 3 !== INDEX) continue;
                const d = workspace.desktops[INDEX];
                const tile = workspace.rootTile(w.output, d).tiles[Math.floor(n/3)];
                const g = w.frameGeometry;
                const ok = workspace.currentDesktop === d && w.desktops.length === 1 &&
                    w.desktops[0] === d && tile.windows.indexOf(w) >= 0 && w.tile === tile;
                print("BOUNDS-VISIT", JSON.stringify([n, ok, g.x, g.y, g.width, g.height]));
            }""".replace("INDEX", str(index)).replace("VISIT", str(visit)))
        expected = set(range(index, 8, 3))
        wait(lambda: LOG.read_text().count(tag) >= len(expected))
        readings = [json.loads(line.split(tag)[1]) for line in LOG.read_text().splitlines() if tag in line]
        assert {r[0] for r in readings} == expected, readings
        for n, owned, *frame in readings:
            assert owned, ("Lost tile on desktop switch", n, visit, frame)
            if seed:
                frames[str(n)] = frame
            else:
                assert max(abs(x-y) for x, y in zip(frame, frames[str(n)])) <= 2, (n, frame, frames[str(n)])
    if seed:
        path.write_text(json.dumps(frames))
        assert not revisions()
        set_state(1)
        wait(lambda: status()["frozen"])
        assert revisions() == [(status()["last"], "exit")]
    else:
        assert pending_tiles == 8, "Background tile associations were lost from the checkpoint"
        assert all(r in ("placement verified", "tile assigned on inactive desktop") for r in reasons), reasons
        wait(lambda: sum(w["reason"] == "placement verified" for w in status()["windows"].values()) == 8)
        assert elapsed < 4, "Complete layout waited for the entire five-second timeout"
        print("Verified all eight tile owners and frame bounds through six desktop switches")


def recover_launch(procs, out, env):
    """Simulate a skipped or failed app and require one real launch and correct placement on the private bus.

    Own all subprocesses in the lab. The desktop entry deliberately differs from the window class.
    Any extra launch, unmatched geometry or timeout fails the run. No real application is launched.
    """
    directory=HOME/".local/share/applications"
    directory.mkdir(parents=True,exist_ok=True)
    launcher=HOME/"launch-fixture"
    launcher.write_text("""#!/bin/bash
set -eu
echo attempt >> "$HOME/attempts"
if [[ ! -e "$HOME/failed" ]]; then touch "$HOME/failed"; exit 16; fi
exec "%s" 0
""" % (BUILD/"fixture"))
    launcher.chmod(0o700)
    (directory/"synthetic.desktop").write_text(
        "[Desktop Entry]\nType=Application\nCategories=Development;IDE;\nName=Retry fixture\nStartupWMClass=org.example.restorefixture\n"
        f"Exec={launcher}\n")
    sp.run(["kbuildsycoca6","--noincremental"],env=env,stdout=out,stderr=out,timeout=8,check=True)
    stamp=time.monotonic_ns()//1000
    skipped = bool(os.getenv("WR_MISSING"))
    if skipped:
        (HOME/"failed").touch()
    else:
        assert sp.run([launcher],env=env,timeout=2).returncode==16
    procs.append(sp.Popen([sys.executable,"tests/failure_bus.py",str(stamp)], stdout=out,stderr=out))
    wait(lambda: (HOME/"test-bus-ready").exists())
    wait(lambda: status()["retryCount"]==1, 19)
    wait(lambda: any(row["reason"]=="placement verified" for row in status()["windows"].values()),8)
    script("recovered","const SEED=false;"+ORACLE)
    wait(lambda:"ORACLE 0 PASS" in LOG.read_text())
    assert (HOME/"attempts").read_text().splitlines()==["attempt"] * (1 if skipped else 2)
    print("Skipped app opened once" if skipped else "Failed launch retried once", "and verified on the saved desktop")


def staggered(procs, out, env, seed):
    """Measure placement on virtual desktops as unrelated clients arrive at different times.

    Start separate fixture processes under the private compositor, appending them to the
    caller's cleanup list. Seed three destinations or replay two with default settings.
    KWin itself measures the time on the wrong desktop. Raise on delays or a wrong frame.
    """
    def launch(label):
        """Start one numbered test client with its own app ID. Propagate launch errors to session()."""
        child_env = dict(env, WR_FIXTURE_APP=f"org.example.staggered{label}")
        client = sp.Popen([BUILD/"fixture", str(label)], env=child_env, stdout=out, stderr=out)
        procs.append(client)
        return client

    if seed:
        for label in range(3):
            launch(label)
        wait(lambda: len(status()["windows"]) == 3)
        assert len({w["app"] for w in status()["windows"].values()}) == 3
        script("seed-staggered", "const SEED=true;" + ORACLE)
        wait(lambda: len({tuple(w["desktops"]) for w in status()["windows"].values()}) == 3)
        set_state(1)
        wait(lambda: status()["frozen"])
        assert revisions() == [(status()["last"], "exit")]
        return

    # KWin can dispatch the scripting wrapper before the native plugin. Inspect the
    # result on the first event-loop turn, regardless of listener registration order.
    script("time-desktops", """
        const timers = [];
        workspace.windowAdded.connect(function(w) {
            if (!w.captionNormal.startsWith("Synthetic-")) return;
            const n = Number(w.captionNormal.split("-")[1]);
            const timer = new QTimer();
            timers.push(timer);
            timer.singleShot = true;
            timer.timeout.connect(function() {
                if (w.desktops.length === 1 && w.desktops[0] === workspace.desktops[n])
                    print("ONMAP", n);
            });
            timer.start(0);
        });
    """)
    first = launch(1)
    wait(lambda: len(status()["windows"]) == 1)
    time.sleep(1)
    before_second = "ONMAP 1" in LOG.read_text()
    launch(2)
    wait(lambda: sum(t["claimed"] for t in status()["targets"].values()) == 2, 18)
    assert before_second and "ONMAP 2" in LOG.read_text(), LOG.read_text()[-900:]
    print("Both clients on the correct desktop by the first event loop turn")
    assert status()["missing"] == 1 and status()["protected"]
    script("verify-staggered", "const SEED=false;" + ORACLE)
    wait(lambda: LOG.read_text().count("ORACLE") == 2)
    assert all(f"ORACLE {n} PASS" in LOG.read_text() for n in (1, 2))

    # A newly opened window must not reuse the first client's already consumed destination.
    stop(first)
    wait(lambda: len(status()["windows"]) == 1)
    launch(1)
    wait(lambda: len(status()["windows"]) == 2)
    time.sleep(.65)
    assert LOG.read_text().count("ONMAP ") == 2
    assert any(row["reason"] == "reserved" for row in status()["windows"].values())
    # Start on A so this client takes the normal same-desktop path. Simulate the manual
    # move on the next KWin turn. Polling from another process can miss the 150 ms window.
    script("change-late-window", """
        workspace.currentDesktop = workspace.desktops[0];
        const intervention = new QTimer();
        intervention.singleShot = true;
        workspace.windowAdded.connect(function(w) {
            if (w.captionNormal !== "Synthetic-0") return;
            intervention.timeout.connect(function() {
                w.desktops = [workspace.desktops[2]];
            });
            intervention.start(0);
        });
    """)
    launch(0)
    wait(lambda: len(status()["windows"]) == 3)
    assert not any(t["claimed"] for t in status()["targets"].values() if t["app"].endswith("staggered0"))
    wait(lambda: any(w["reason"] == "user-controlled" for w in status()["windows"].values()))
    time.sleep(.65)
    snapshot = status()
    manual = [w for w in snapshot["windows"].values() if w["reason"] == "user-controlled"]
    assert len(manual) == 1 and [snapshot["names"][d] for d in manual[0]["desktops"]] == ["C"]
    assert sum(t["claimed"] for t in snapshot["targets"].values()) == 2
    print("Independent placement, consumed destinations and early manual control passed")


def browse_history():
    """Save two positions and restore the older one after a manual edit on the disposable compositor.

    Check both real frames through KWin, the latest source, the privacy boundary and cancelled
    logout behavior. Any movement after exclusion, silent promotion or stale ID acceptance fails.
    """
    script("first-save", "const SEED=true;" + ORACLE)
    wait(lambda: len({tuple(w["desktops"]) for w in status()["windows"].values()}) == 2)
    wait(lambda: all(w["frame"][0] in (80, 910) for w in status()["windows"].values()))
    assert control("SaveNow") == "true"
    older = status()["source"]
    script("second-save", """
        for (const w of workspace.windowList()) {
            if (!w.captionNormal.startsWith("Synthetic-")) continue;
            w.desktops = [workspace.desktops[2]];
            w.frameGeometry = {x:400, y:700, width:500, height:356};
        }
    """)
    wait(lambda: all(w["frame"][0] == 400 for w in status()["windows"].values()))
    assert control("SaveNow") == "true"
    latest = status()["source"]
    raw = control("Layouts")
    rows = json.loads(raw)["layouts"]
    assert [r["id"] for r in rows] == [latest, older] and latest != older
    assert all(len(r["windows"]) == 2 and r["reason"] == "manual" for r in rows)
    assert all(field not in raw for field in ("hint", "Synthetic-", "salt", "generation", "parts", "instance"))
    before = revisions()
    assert control("RestoreRevision", str(latest + 1)) == "false"
    assert control("RestoreRevision", str(older)) == "true"
    wait(lambda: all(w["reason"] == "placement verified" for w in status()["windows"].values()))
    script("verify-history", "const SEED=false;" + ORACLE)
    wait(lambda: all(f"ORACLE {n} PASS" in LOG.read_text() for n in (0, 1)))
    assert status()["source"] == latest and revisions() == before and status()["retryCount"] == 0
    set_state(1)
    wait(lambda: status()["frozen"])
    set_state(2)
    wait(lambda: not status()["frozen"])
    assert revisions() == before and status()["source"] == latest
    assert control("RestoreRevision", str(latest)) == "true"
    wait(lambda: all(w["frame"][0] == 400 for w in status()["windows"].values()))
    with (CONFIG / "KWorkspaceRecall/Service.conf").open("a") as prefs:
        prefs.write("\n[General]\nExclude=org.example.restorefixture\n")
    control("Reload")
    wait(lambda: status()["excluded"] == 2)
    assert "restorefixture" not in control("Layouts")
    assert control("RestoreRevision", str(older)) == "false"
    print("History preview, restore in both directions, exclusions and cancelled logout passed")


def session(order, seed=False, mode="normal"):
    """Create a separate compositor and helper. Require a correlated inventory and independent placement evidence."""
    procs = []
    try:
        with LOG.open("w") as out:
            procs.append(sp.Popen([HELPER], stdout=out, stderr=out,env=dict(os.environ,WAYLAND_DISPLAY="wr-test")))
            wait(lambda: SERVICE in bus())
            extra=[]
            if mode=="xcb":
                extra=["--xwayland","--exit-with-session",
                       "/usr/bin/env QT_QPA_PLATFORM=xcb '"+str(BUILD/"fixture")+"' "+" ".join(map(str,order))]
            procs.append(sp.Popen(["kwin_wayland","--virtual","--width","5120","--height","1440",
                                   "--socket","wr-test",*extra], stdout=out, stderr=out))
            wait(lambda: status()["configured"])
            confirm_owner(procs[1])
            assert mapped(procs[1], "kwin/plugins/kworkspacerecall.so")
            loaded = bus(KW, "/Plugins", "org.kde.KWin.Plugins.LoadedPlugins").splitlines()
            assert "kworkspacerecall" in loaded and (not PEER or PEER in loaded), loaded
            print("Private KWin LoadedPlugins confirmed:", "kworkspacerecall", PEER or "")
            env = dict(os.environ, WAYLAND_DISPLAY="wr-test", QT_QPA_PLATFORM="wayland")
            if mode == "projects":
                env["WR_DOCUMENT"] = "before.txt" if seed else "after.txt"
            if mode == "staggered":
                staggered(procs, out, env, seed)
                return
            if mode=="retry":
                recover_launch(procs, out, env)
                return
            if mode=="ambiguous":
                env["AMBIGUOUS"] = "1"
            elif not seed and mode!="state-seed":
                env["LATE"] = "1"
            launched=time.monotonic()
            if mode!="xcb":
                procs.append(sp.Popen([BUILD/"fixture", *map(str, order)], env=env, stdout=out, stderr=out))
            wait(lambda: len(status()["windows"])==len(order))
            if mode == "history":
                browse_history()
                return
            if mode == "defaults":
                # With a single app window, no preferences or title fingerprints are needed.
                assert status()["automatic"] and status()["saveOnExit"]
                if seed:
                    script("fresh", "const SEED=true;"+ORACLE)
                    wait(lambda: list(status()["windows"].values())[0]["frame"] == [80,60,500,356])
                    assert not revisions()
                    set_state(0)
                    wait(lambda: status()["frozen"])
                    set_state(1)
                    assert revisions() == [(status()["last"], "exit")]
                else:
                    wait(lambda: list(status()["windows"].values())[0]["reason"] == "placement verified")
                    script("fresh-check", "const SEED=false;"+ORACLE)
                    wait(lambda: "ORACLE 0 PASS" in LOG.read_text())
                    print("Fresh preferences and no manual save restored the exact window on the next login")
                return
            if mode in ("partial-tiles", "missing-monitor"):
                # A stable subset must not preempt the remaining client's or output's observation period.
                time.sleep(1.3)
                snapshot = status()
                assert snapshot["missing"] == int(mode == "partial-tiles") and snapshot["protected"]
                assert not any(t["claimed"] for t in snapshot["targets"].values())
                wait(lambda: any(t["claimed"] for t in status()["targets"].values()), 6)
                elapsed = time.monotonic() - launched
                assert elapsed >= 4.6, elapsed
                print(f"{mode} kept the five-second deadline ({elapsed:.2f}s from launch)")
                return
            if mode == "tiles":
                tile_cycle(seed, launched)
                return
            if mode=="controls":
                before = revisions()
                cfg=CONFIG/"KWorkspaceRecall/Service.conf"
                with cfg.open("a") as prefs:
                    prefs.write("SaveOnExit=false\nAutomatic=false\n")
                control("Reload")
                wait(lambda: status()["configured"])
                assert not status()["saveOnExit"] and not status()["automatic"]
                set_state(1)
                wait(lambda: status()["frozen"])
                assert revisions() == before
                set_state(2)
                wait(lambda: not status()["frozen"])
                assert control("SaveNow") == "true"
                assert revisions()[-1][1] == "manual"
                control("Pause")
                time.sleep(1.3)
                state=status()
                assert not state["automatic"] and not any(t["claimed"] for t in state["targets"].values())
                cfg.write_text("[General]\nExclude=org.example.restorefixture\n")
                control("Reload")
                wait(lambda: status()["excluded"]==len(order) and not status()["windows"])
                before = revisions()
                set_state(0)
                wait(lambda: status()["frozen"])
                assert revisions() == before
                set_state(2)
                wait(lambda: not status()["frozen"])
                assert control("Forget")=="true"
                assert status()["suspended"] and status()["source"]==0
                with sqlite3.connect(HOME/".local/state/kworkspacerecall/history.db") as db:
                    assert db.execute("SELECT count(*) FROM revisions").fetchone()[0]==0
                print("Opt-outs, manual save, pause, empty exit, exclusion and private history clearing passed")
                return
            if mode == "same-session":
                # A manual save stops the startup decision. A new helper must not move these windows.
                assert control("SaveNow") == "true"
                old = revisions()
                script("late-edit", """
                for (const w of workspace.windowList()) {
                    if (w.captionNormal === "Synthetic-1") w.frameGeometry={x:1111,y:85,width:500,height:356};
                }""")
                wait(lambda: any(w["frame"][0]==1111 for w in status()["windows"].values()))
                stop(procs[0])
                wait(lambda: SERVICE not in bus())
                procs.append(sp.Popen([HELPER],stdout=out,stderr=out))
                wait(lambda: SERVICE in bus())
                wait(lambda: status()["configured"] and len(status()["windows"])==len(order))
                time.sleep(1.4)
                state = status()
                assert revisions() == old and not state["protected"]
                assert not any(t["claimed"] for t in state["targets"].values())
                assert any(w["frame"][0]==1111 for w in state["windows"].values())
                set_state(1)
                wait(lambda: status()["frozen"])
                assert revisions()[-1][1] == "exit" and len(revisions()) == len(old)+1
                print("Helper restart preserved live window edits and saved them on direct quit")
                return
            if mode=="state-seed":
                script("states", """
                for (const w of workspace.windowList()) {
                    if (w.captionNormal==="Synthetic-0") w.onAllDesktops=true;
                    if (w.captionNormal==="Synthetic-1") w.minimized=true;
                    if (w.captionNormal==="Synthetic-2") w.setMaximize(true,true);
                    if (w.captionNormal==="Synthetic-3") w.tile=workspace.rootTile(w.output,workspace.currentDesktop).tiles[0];
                }""")
                time.sleep(.55)
                assert control("SaveNow")=="true"
                with sqlite3.connect(HOME/".local/state/kworkspacerecall/history.db") as db:
                    data=db.execute("SELECT body FROM revisions WHERE promoted=1 ORDER BY id DESC LIMIT 1").fetchone()[0]
                    assert sorted(w["maximize"] for w in json.loads(data)["windows"].values())==[0,0,0,3]
                return
            if mode=="states":
                time.sleep(2)
                script("statescheck","""
                for (const w of workspace.windowList()) {
                    const n=Number(w.captionNormal.split("-")[1]);
                    const success=[w.onAllDesktops,w.minimized,Number(w.maximizeMode)===3,
                      w.tile!==null && w.tile===workspace.rootTile(w.output,workspace.currentDesktop).tiles[0]];
                    print("STATE",n,success[n] ? "PASS":"FAIL",w.maximizeMode, w.frameGeometry.width,w.frameGeometry.height);
                }""")
                wait(lambda: LOG.read_text().count("STATE")>=4)
                assert LOG.read_text().count("PASS")==4
                assert sum(w["reason"]=="placement verified" for w in status()["windows"].values())==4
                print("pinned, minimized, maximized and custom tile passed")
                return
            if mode=="crash":
                procs[0].kill()
                procs[0].wait()
                wait(lambda: SERVICE not in bus())
                assert KW in bus()
                assert bus(KW,"/Scripting","org.kde.kwin.Scripting.isScriptLoaded","rememberwindowpositions")=="false"
                procs.append(sp.Popen([HELPER],stdout=out,stderr=out))
                wait(lambda: SERVICE in bus())
                wait(lambda: status()["configured"] and len(status()["windows"])==len(order))
                print("helper crash and reconnect passed")
            if seed:
                assert status()["automatic"] and status()["saveOnExit"]
                script("seed", "const SEED=true;"+ORACLE)
                wait(lambda: len({tuple(w["desktops"]) for w in status()["windows"].values()})==3)
                time.sleep(1)
                assert not revisions(), "A normal session must not write the login layout"
            elif mode=="ambiguous":
                time.sleep(1.25)
                assert all(w["reason"]=="ambiguous" for w in status()["windows"].values())
                assert status()["protected"]
                state=status()
                assert state["missing"]==8
                panel = PLUGINS / "plasma/kcms/systemsettings/kcm_kworkspacerecall.so"
                sp.run([BUILD/"settings-test",panel],check=True,timeout=6)
                print("Window selection exposed compatible destinations in the packaged settings panel")
                handle=next(iter(state["windows"]))
                slot=next(iter(state["targets"]))
                assert control("Assign",handle,slot)=="true"
                wait(lambda: status()["windows"][handle]["reason"]=="placement verified")
                assert status()["targets"][slot]["claimed"]
                assert control("Assign",handle,slot)=="false"
                print("ambiguous windows skipped, explicit assignment verified")
                return
            elif mode=="manual":
                script("intervene", """
                for (const w of workspace.windowList()) {
                    if(w.captionNormal==="Synthetic-0") w.desktops=[workspace.desktops[2]];
                }""")
                wait(lambda: any(w["reason"]=="user-controlled" for w in status()["windows"].values()))
                time.sleep(1.3)
                state=status()
                assert sum(w["reason"]=="placement verified" for w in state["windows"].values())==9
                assert any(w["reason"]=="user-controlled" for w in state["windows"].values())
                before = revisions()
                set_state(0)
                wait(lambda: status()["frozen"])
                assert status()["last"] > state["source"]
                with sqlite3.connect(HOME/".local/state/kworkspacerecall/history.db") as db:
                    data = db.execute("SELECT body FROM revisions ORDER BY id DESC LIMIT 1").fetchone()[0]
                    handle = next(k for k,v in state["windows"].items() if v["reason"]=="user-controlled")
                    saved = json.loads(data)["windows"][handle]
                    assert saved["desktops"] == state["windows"][handle]["desktops"]
                set_state(2)
                wait(lambda: not status()["frozen"])
                assert revisions() == before
                print("Manual desktop change saved at exit, previous layout recovered on cancellation")
                return
            else:
                wait(lambda: sum(w["reason"]=="placement verified" for w in status()["windows"].values())==len(order))
                durations.append(time.monotonic()-launched)
            script("verify", "const SEED=false;"+ORACLE)
            wait(lambda: LOG.read_text().count("ORACLE")>=len(order))
            lines = [line.split("ORACLE ")[1].split() for line in LOG.read_text().splitlines() if "ORACLE " in line]
            assert sorted(int(line[0]) for line in lines)==sorted(order)
            assert all(line[1]=="PASS" for line in lines), lines
            assert not status()["error"]
            if seed and mode not in ("xcb", "projects"):
                check_freeze()
            else:
                set_state(1)
                wait(lambda: status()["frozen"])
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


def baseline(script_dir):
    """Compare a bare virtual KWin with an optional local script. Never start our helper or enable our plugin."""
    link=HOME/".local/share/kwin/scripts/rememberwindowpositions"
    for use_script in (False,True):
        if use_script:
            link.parent.mkdir(parents=True,exist_ok=True)
            link.symlink_to(Path(script_dir).resolve(),target_is_directory=True)
        settings=("[Desktops]\nNumber=3\nName_1=A\nName_2=B\nName_3=C\n[Plugins]\n"
                  "kworkspacerecallEnabled=false\nrememberwindowpositionsEnabled="+str(use_script).lower()+
                  "\n[Script-rememberwindowpositions]\nsessionRestore=true\nliveBackupInterval=1\n")
        (CONFIG/"kwinrc").write_text(settings)
        for seed in (True,False):
            with LOG.open("w") as out:
                server=sp.Popen(["kwin_wayland","--virtual","--width","5120","--height","1440",
                                 "--socket","wr-test"],stdout=out,stderr=out)
                client=None
                try:
                    wait(lambda: KW in bus())
                    confirm_owner(server)
                    time.sleep(.4)
                    assert SERVICE not in bus()
                    assert bus(KW,"/Scripting","org.kde.kwin.Scripting.isScriptLoaded",
                               "rememberwindowpositions")==str(use_script).lower()
                    env=dict(os.environ,WAYLAND_DISPLAY="wr-test",QT_QPA_PLATFORM="wayland")
                    labels=list(range(10))
                    if not seed:
                        labels.reverse()
                        env["LATE"]="1"
                    client=sp.Popen([BUILD/"fixture", *map(str,labels)], env=env,stdout=out,stderr=out)
                    time.sleep(1)
                    if seed:
                        script("seed","const SEED=true;"+ORACLE)
                    time.sleep(2 if seed or not use_script else 17)
                    script("verify","const SEED=false;"+ORACLE)
                    wait(lambda: LOG.read_text().count("ORACLE")>=10)
                    lines=[line for line in LOG.read_text().splitlines() if "ORACLE " in line]
                    correct=sum(" PASS " in line for line in lines)
                    assert len(lines)==10 and (not seed or correct==10)
                    print("RWP" if use_script else "KWin alone","seed" if seed else "restore",correct,"of 10 exact,",sum("RIGHT" in l for l in lines),"correct desktops")
                    confirm_owner(server)
                    set_state(1)
                    assert bus(KW,"/Session","org.kde.KWin.Session.closeWaylandWindows")=="true"
                    bus(KW, "/Session", "org.kde.KWin.Session.quit")
                    server.wait(4)
                except Exception:
                    print(LOG.read_text()[-1200:])
                    raise
                finally:
                    stop(server)
                    if client:
                        stop(client)
                    wait(lambda: KW not in bus())
                    if use_script and seed:
                        settings=[f for f in CONFIG.rglob("*") if f.is_file()]
                        print("Saved synthetic label evidence:",[(f.name, f.read_bytes().lower().count(b"synthetic")) for f in settings])


if os.environ.get("WR_BASELINE"):
    baseline(os.environ["WR_BASELINE"])
    sys.exit(0)

count = int(sys.argv[1])
assert 1 <= count <= 100
check_settings()
labels = list(range(10))
if os.getenv("WR_HISTORY"):
    session([1, 0], mode="history")
    sys.exit(0)
if os.environ.get("WR_STAGGERED"):
    (CONFIG / "KWorkspaceRecall/Service.conf").unlink()
    session([], seed=True, mode="staggered")
    for _ in range(count):
        session([], mode="staggered")
    sys.exit(0)
if os.environ.get("WR_RETRY") or os.environ.get("WR_MISSING"):
    session([0],seed=True,mode="defaults")
    if os.environ.get("WR_MISSING"):
        with (CONFIG / "KWorkspaceRecall/Service.conf").open("a") as config:
            config.write("\n[General]\nRetryFailedLaunches=false\nLaunchApps=org.example.restorefixture\n")
    session([0],mode="retry")
    sys.exit(0)
if TILE_TEST:
    session(list(range(8)), seed=True, mode="tiles")
    session(list(range(7)), mode="partial-tiles")
    session(list(reversed(range(8))), mode="tiles")
    # The helper is stopped. Model a disconnected destination only in the disposable fixture.
    with sqlite3.connect(HOME / ".local/state/kworkspacerecall/history.db") as db:
        revision, blob = db.execute("SELECT id, body FROM revisions WHERE promoted=1 ORDER BY id DESC LIMIT 1").fetchone()
        synthetic = json.loads(blob)
        next(iter(synthetic["windows"].values()))["output"] = "absent-virtual-monitor"
        db.execute("UPDATE revisions SET body=? WHERE id=?", (json.dumps(synthetic).encode(), revision))
    session(list(range(8)), mode="missing-monitor")
    sys.exit(0)
if PEER:
    session(labels, seed=True)
    session(list(reversed(labels)))
    sys.exit(0)
if os.environ.get("WR_XCB"):
    session(labels,seed=True,mode="xcb")
    session(list(reversed(labels)),mode="xcb")
    sys.exit(0)
if os.environ.get("WR_STATES"):
    session([0,1,2,3],mode="state-seed")
    session([3,2,1,0],mode="states")
    sys.exit(0)
if os.environ.get("WR_PROJECTS"):
    session([0, 1, 2], seed=True, mode="projects")
    session([2, 0, 1], mode="projects")
    with sqlite3.connect(HOME / ".local/state/kworkspacerecall/history.db") as history:
        for (body,) in history.execute("SELECT body FROM revisions"):
            assert b"Synthetic-" not in body and b".txt" not in body
    print("Changed documents, repeated editor names and reversed project windows matched privately")
    sys.exit(0)
session(labels, seed=True)
session([0,1],mode="ambiguous")
session(labels,mode="manual")
session(labels,mode="crash")
durations.clear()
rng = random.Random(42)
for cycle in range(count):
    if cycle==0:
        labels.reverse()
    else:
        rng.shuffle(labels)
    session(labels)

print(f"{count} virtual launches / {len(labels)*count} checked windows. Launch to helper confirmation "
      f"median {statistics.median(durations):.3f}s p95 {sorted(durations)[math.ceil(count*.95)-1]:.3f}s")
session([0,1],mode="same-session")
session([0,1,2,3],mode="state-seed")
session([3,2,1,0],mode="states")
session([0,1],mode="controls")
# Forget cleared the disposable history. Start again without any preference keys or helper running.
(CONFIG / "KWorkspaceRecall/Service.conf").unlink()
session([0],seed=True,mode="defaults")
session([0],mode="defaults")
