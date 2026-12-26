#!/usr/bin/env python3
"""Drive disposable services serially. No live KWin changes or manager environment imports."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]
UNIT_DIR = Path(os.environ["XDG_RUNTIME_DIR"]) / "systemd/user"
CONF = (ROOT / "packaging/kworkspacerecall.conf").read_text()
ENV_NAME = "kworkspacerecall-kwin.env"


def manager(*args, check=True):
    """Run a bounded user manager command on the driver thread. Return stdout or raise on unexpected failure."""
    return sp.run(["systemctl", "--user", *args], text=True, check=check,
                  stdout=sp.PIPE, timeout=25).stdout.strip()


def launch(root, sections, inherited, stale=False):
    """Launch ordered sections under root with inherited paths and optional stale data.

    Return the child's path, gate and file mode. Retire the unit on success or failure.
    Propagate service or I/O errors and fail on leaked environment files.
    """
    name = "kworkspacerecall-probe-" + uuid.uuid4().hex + ".service"
    unit = UNIT_DIR / name
    snippets = UNIT_DIR / (name + ".d")
    result = root / "result"
    result.unlink(missing_ok=True)
    if stale:
        (root / ENV_NAME).write_text('QT_PLUGIN_PATH="/stale"\n')
    # Seed via a separate optional file, never via the installer's shell.
    quoted = inherited.replace("\\", "\\\\").replace('"', '\\"')
    (root / "initial").write_text(f'QT_PLUGIN_PATH="{quoted}"\n')
    snippets.mkdir(mode=0o700)
    try:
        with unit.open("x") as f:
            f.write(f"""[Service]
Type=oneshot
Environment=HOME={root}
EnvironmentFile={root}/initial
ExecStart=/usr/bin/python3 -I {root}/report.py
""")
        for number, section in enumerate(sections):
            # Relocate only the two systemd roots. The commands and their relative order stay intact.
            (snippets / f"{number:02}.conf").write_text(section.replace("%t", str(root)).replace("%h", str(root)))
        manager("daemon-reload")
        manager("start", name)
        data = json.loads(result.read_text())
        assert not (root / ENV_NAME).exists() and not (root / "peer.env").exists()
        return data
    finally:
        manager("stop", name, check=False)
        if manager("is-failed", name, check=False) == "failed":
            manager("reset-failed", name, check=False)
        unit.unlink(missing_ok=True)
        shutil.rmtree(snippets)
        manager("daemon-reload")


def exercise(root, peer_root, peer_id):
    """Run probes under root, optionally loading peer_id from peer_root in the private lab.

    Write only temporary fixtures and probe units. Print progress and return nothing.
    Raise on test mismatch, launch failure or timeout.
    """
    base = root / ".local/lib/kworkspacerecall"
    base.mkdir(parents=True)
    hook = base / "kwin-plugin-path"
    shutil.copy2(ROOT / "scripts/kwin-plugin-path", hook)
    own = str(base / "plugins")
    Path(own).symlink_to(ROOT / "builddir", target_is_directory=True)
    other = str(peer_root.resolve(strict=True)) if peer_root else str(root / "another provider")
    if any(char in other for char in ":\r\n"):
        raise ValueError("Expected one plugin directory")
    # Keep the supplied directory out of the unit's command syntax.
    (root / "peer-root").write_text(other)
    (root / "report.py").write_text('''import json,os,pathlib
root=pathlib.Path(__file__).parent
file=root/"kworkspacerecall-kwin.env"
(root/"result").write_text(json.dumps([os.environ.get("QT_PLUGIN_PATH"),
    os.environ.get("KWORKSPACERECALL_ARMED"),file.stat().st_mode&0o777 if file.exists() else None]))
''')
    # The stand-in is independent of the production helper. It never uses a real provider's environment file.
    (root / "peer.py").write_text('''import os,pathlib
other=pathlib.Path(__file__).with_name("peer-root").read_text()
value=":".join(filter(None,[os.environ.get("QT_PLUGIN_PATH"),other]))
pathlib.Path(__file__).with_name("peer.env").write_text("QT_PLUGIN_PATH="+
    chr(34)+value.replace(chr(92),chr(92)*2).replace(chr(34),chr(92)+chr(34))+chr(34)+"\\n")
''')
    peer = """[Service]
EnvironmentFile=-%t/peer.env
ExecStartPre=-/usr/bin/rm -f -- %t/peer.env
ExecStartPre=-/usr/bin/python3 -I %t/peer.py
ExecStartPost=-/usr/bin/rm -f -- %t/peer.env
"""
    seed = """/a b:/single'quote:/do"uble:/back\\slash:/literal$HOME:/end\\"""
    for order, paths in (([peer, CONF], [other, own]), ([CONF, peer], [own, other])):
        data = launch(root, order, seed, stale=True)
        assert data == [":".join([seed, *paths]), "1", 0o600], data
        print("Observed real service order:", "Recall first" if order[0] == CONF else "peer first")
        if peer_root:
            # Consume the path actually reported by the systemd child, with an otherwise clean environment.
            env = dict(PATH="/usr/bin", LANG="C.UTF-8", WR_PROBE_PATH=data[0],
                       KWORKSPACERECALL_ARMED=data[1], WR_PEER_ID=peer_id)
            sp.run([str(ROOT / "scripts/lab.sh"), "1"], cwd=ROOT, env=env, check=True, timeout=90)
    assert launch(root, [CONF], "") == [own, "1", 0o600]
    assert launch(root, [CONF], f":/a:{own}::/b:{own}/:") == [f"/a:/b:{own}", "1", 0o600]
    for remaining, expected in (([peer], other), ([], ""), ([CONF], own), ([], "")):
        assert launch(root, remaining, "/base")[0] == "/base" + (":" + expected if expected else "")
    print("Empty and duplicate paths and both provider removal orders passed")
    # An absent cleanup command must not turn an optional path into a login dependency.
    for substitute in ("/missing/kwr-cleanup", "/usr/bin/false"):
        broken = CONF.replace("ExecCondition=-/usr/bin/rm", "ExecCondition=-" + substitute)
        assert launch(root, [broken], "") == [own, "1", 0o600]
    broken_peer = peer.replace("/usr/bin/python3 -I %t/peer.py", "/usr/bin/false")
    for order in ([CONF, broken_peer], [broken_peer, CONF]):
        assert launch(root, order, "/base", stale=True) == ["/base:" + own, "1", 0o600]
    print("Failed peer helper preserved Recall in either order")
    hook.unlink()
    for failure in ("missing", "nonzero"):
        if failure == "nonzero":
            hook.write_text("#!/bin/sh\nexit 19\n")
            hook.chmod(0o700)
        for order in ([CONF, peer], [peer, CONF]):
            data = launch(root, order, "/base", stale=True)
            assert data == ["/base:" + other, "1", None], data
    print("Stale-file cleanup, missing and failing helper passed without blocking the child")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--peer-root", type=Path)
    parser.add_argument("--peer-id")
    options = parser.parse_args()
    if bool(options.peer_root) != bool(options.peer_id):
        parser.error("Supply both --peer-root and --peer-id for the optional two-plugin check")
    UNIT_DIR.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(prefix="kwr-unit-", dir=os.environ["XDG_RUNTIME_DIR"]) as directory:
        exercise(Path(directory), options.peer_root, options.peer_id)
