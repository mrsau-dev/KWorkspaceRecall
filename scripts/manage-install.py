#!/usr/bin/python3 -I
"""KWorkspaceRecall's per-user, serial installer. Never reload KWin or import environment from the caller.

All operations run on the invoking thread. Errors propagate to the transaction boundary.
Only program files owned by this project enter the manifest. Preferences and SQLite data
are never serialized by this tool, including during the previous product's rename.
"""
from contextlib import ExitStack
from hashlib import sha256
import errno
import json
import os
from pathlib import Path
import signal
import subprocess as sp
import sys
import tempfile

HOME = Path.home()
LIB = HOME / ".local/lib"
BIN = HOME / ".local/bin"
APPS = HOME / ".local/share/applications"
UNITS = HOME / ".config/systemd/user"
DROPS = UNITS / "plasma-kwin_wayland.service.d"
OLD, NEW = "workspace-restore", "kworkspacerecall"
BASE = LIB / NEW
UNIT = UNITS / (NEW + ".service")
DROP = DROPS / (NEW + ".conf")
APP = APPS / "org.kde.KWorkspaceRecall.desktop"
MANIFEST = BASE / "installed.json"
SCRIPTS = Path(__file__).resolve().parent
PACKAGE = SCRIPTS.parent / "packaging"
BUILD = SCRIPTS.parent / "builddir"
BRIDGE = Path("kwin/plugins/kworkspacerecall.so")
PANEL = Path("plasma/kcms/systemsettings/kcm_kworkspacerecall.so")
SERVICE = "kworkspacerecall.service"
CONFIG = HOME / ".config/KWorkspaceRecall"
STATE = HOME / ".local/state/kworkspacerecall"
# Exact release files. Never infer ownership from a merged Environment= string or a substring match.
LEGACY = {
    "workspace-restore.conf": "11ba234d2adbbd2531f4b5bb017f2682ba478a63552807294e5ffe84096c4874",
    "workspace-restore.service": "d64abe59f15c5942350e9aadce6e8ce01e62ff678cbab25045fb87ea01abe192",
    "workspace-restore": "8427deffc486dc5fa62b5d2f0d1432d5cb75df8feb48f4109cdb81f00ecb40a5",
    "kworkspacerecall.conf": "d30563a5fcb9c505ab9cdb4e2355563bb977e2fc780726cdf99105d5d05a4864",
    "kworkspacerecall": "57a9dc0b86a887a6f4932beb57d3a2da35f8c8ebb96467268645096cfce29d5f",
}


def require(ok, reason):
    """Return normally if ok. Otherwise raise the supplied diagnostic without changing files."""
    if not ok:
        raise RuntimeError(reason)


def run(*args):
    """Execute literal arguments without a shell. Return trimmed stdout or raise on failure or timeout."""
    return sp.check_output(args, text=True, timeout=25).strip()


def system(*args):
    """Run a bounded user-service action. Return stdout or raise if the manager rejects the action."""
    return run("systemctl", "--user", *args)


def plugin(key):
    """Read one KWin Plugins key. Return its string or 'absent'. Propagate configuration read failures."""
    return run("kreadconfig6", "--file", "kwinrc", "--group", "Plugins", "--key", key, "--default", "absent")


def set_plugin(key, value):
    """Write or delete one project startup key. Return nothing. A failed write aborts the transaction."""
    require(key in ("workspacerestoreEnabled", "kworkspacerecallEnabled"), "Unexpected startup key")
    run("kwriteconfig6", "--file", "kwinrc", "--group", "Plugins", "--key", key,
        "--delete" if value == "absent" else value)


def absent(path):
    """Reject an existing path, including a broken symbolic link. No writes or return value."""
    require(not os.path.lexists(path), f"Refusing to replace {path}")


def regular(path):
    """Return owned, regular-file bytes. Reject links, foreign ownership and missing files before mutation."""
    require(path.is_file() and not path.is_symlink() and path.stat().st_uid == os.geteuid(),
            f"Expected an owned file at {path}")
    return path.read_bytes()


def digest(path):
    """Return an exact content fingerprint of an owned file. Fail on missing or unreadable input."""
    return sha256(regular(path)).hexdigest()


def known_release(path):
    """Refuse a custom legacy file before any service operation. No side effects on success."""
    require(digest(path) == LEGACY[path.name], f"Unrecognized or edited installation file: {path}")


def replace(path, data, mode):
    """Publish data at path with mode using an atomic rename. Return nothing. Clean up and raise on failure."""
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".kwr-", delete=False) as tmp:
        name = Path(tmp.name)
        try:
            tmp.write(data)
            tmp.flush()
            os.fchmod(tmp.fileno(), mode)
            tmp.close()
            os.replace(name, path)
        finally:
            name.unlink(missing_ok=True)


def remove_empty(path):
    """Remove one known empty install directory. Leave populated or missing directories alone. Propagate other errors."""
    try:
        path.rmdir()
    except OSError as error:
        if error.errno not in (errno.ENOENT, errno.ENOTEMPTY):
            raise


def change(undo, path, data=None, mode=0o600):
    """Write bytes or remove one program file. Register reversal on the supplied stack. Raise on unsafe paths."""
    if os.path.lexists(path):
        before = regular(path)
        permissions = path.stat().st_mode & 0o777
        if data == before and permissions == mode:
            return
        undo.callback(replace, path, before, permissions)
    else:
        require(data is not None, f"Missing {path}")
        # Record only directories actually created by this transaction.
        for directory in reversed(path.parents):
            if not directory.exists():
                directory.mkdir(mode=0o700)
                undo.callback(remove_empty, directory)
        undo.callback(path.unlink, missing_ok=True)
    if data is None:
        path.unlink()
    else:
        replace(path, data, mode)


def program_files():
    """Return the fixed removal allowlist without I/O. No manifest input can extend this set."""
    return [UNIT, DROP, BIN / NEW, APP, BASE / "kwin-plugin-path", BASE / "manage-install.py",
            BASE / "plugins" / BRIDGE, BASE / "plugins" / PANEL, BASE / (NEW + "-service")]


def inventory():
    """Return relative names and file digests for this installation. Raise if an expected file is unsafe."""
    return {str(p.relative_to(HOME)): digest(p) for p in program_files()}


def check_inventory():
    """Compare every installed program with the manifest. Refuse edits without touching custom files."""
    require(json.loads(regular(MANIFEST)) == inventory(), "Edited installation detected. No changes made.")


def desktop():
    """Render the application's desktop entry for the current HOME. Return bytes or raise on invalid text."""
    launcher = str(BIN / NEW)
    require(not any(c in launcher for c in '\r\n'), "Invalid launcher path")
    for char in ('\\', '"', '`', '$'):
        launcher = launcher.replace(char, '\\' + char)
    launcher = launcher.replace('\\', '\\\\').replace('%', '%%')
    text = (PACKAGE / APP.name).read_text().replace("Exec=kcmshell6 kcm_kworkspacerecall",
                                                    f'Exec="{launcher}" settings')
    return (text + 'Actions=Test;\n\n[Desktop Action Test]\nName=Start restore test at next login\n'
            f'Exec="{launcher}" gui-test\n').encode()


def discovery(undo):
    """Register file recovery on undo, install discovery files and record ownership. Return nothing or raise."""
    for name in ("kwin-plugin-path", "manage-install.py"):
        change(undo, BASE / name, (SCRIPTS / name).read_bytes(), 0o700)
    change(undo, BIN / NEW, (SCRIPTS / NEW).read_bytes(), 0o700)
    change(undo, DROP, (PACKAGE / DROP.name).read_bytes())
    change(undo, MANIFEST, json.dumps(inventory(), sort_keys=True).encode())


def refresh(undo):
    """Update a known installation and reload the manager. Return nothing or raise with rollback on undo.

    No helper activation, preference writes, database operations or shortcut edits occur on this path.
    """
    require(regular(UNIT) == (PACKAGE / UNIT.name).read_bytes(), "Edited user service. No changes made.")
    if os.path.lexists(MANIFEST):
        check_inventory()
        require(regular(DROP) == (PACKAGE / DROP.name).read_bytes(), "Unknown discovery hook")
    else:
        known_release(DROP)
        known_release(BIN / NEW)
        for name in ("kwin-plugin-path", "manage-install.py"):
            absent(BASE / name)
        require(regular(APP) == desktop(), "Custom launcher. No changes made.")
        # The pre-manifest installation must match this build's binaries exactly.
        for relative in (BRIDGE, PANEL):
            require(regular(BASE / "plugins" / relative) == (BUILD / relative).read_bytes(),
                    f"Unknown module {relative}")
        require(regular(BASE / (NEW + "-service")) == (BUILD / (NEW + "-service")).read_bytes(),
                "Unknown service binary")
    undo.callback(system, "daemon-reload")
    discovery(undo)
    system("daemon-reload")


def restart_previous(name, enabled, active):
    """Reload units and restore name according to its prior enabled and active flags. Raise on failure, else return None."""
    system("daemon-reload")
    if enabled:
        system("enable", name)
    if active:
        system("start", name)


def retire_legacy(undo):
    """Verify 0.1.0, stop its helper and move its state intact. Return nothing or raise with recovery on undo."""
    old = LIB / OLD
    old_unit = UNITS / (OLD + ".service")
    old_drop = DROPS / (OLD + ".conf")
    old_app = APPS / "org.kde.WorkspaceRestore.desktop"
    for path in (old_unit, old_drop, BIN / OLD):
        known_release(path)
    expected = desktop().replace(b"KWorkspaceRecall", b"Workspace Restore").replace(b"kworkspacerecall",
                                                                                     b"workspace-restore")
    require(regular(old_app) == expected, "Custom legacy shortcut. No changes made.")
    system("is-enabled", "--quiet", old_unit.name)
    system("is-active", "--quiet", old_unit.name)
    loaded = run("qdbus6", "org.kde.KWin", "/Plugins", "org.kde.KWin.Plugins.LoadedPlugins").splitlines()
    require(not {"workspacerestore", NEW}.intersection(loaded), "Refusing migration with a live bridge")
    require(plugin("workspacerestoreEnabled") == "true", "Unknown legacy plugin state")
    tracked = [old / "previous-script", old / "workspace-restore-service",
               old / "plugins/kwin/plugins/workspacerestore.so",
               old / "plugins/plasma/kcms/systemsettings/kcm_workspacerestore.so"]
    if (old / "switched").exists():
        tracked.append(old / "switched")
    for path in tracked:
        require(not any(p.is_symlink() for p in path.parents if p.is_relative_to(old)), "Legacy link")
        regular(path)
    moves = [(HOME / ".config/WorkspaceRestore", CONFIG, "Service.conf"),
             (HOME / ".local/state/workspace-restore", STATE, "history.db")]
    for src, dst, filename in moves:
        absent(dst)
        require(not src.is_symlink() and (src / filename).is_file() and not (src / filename).is_symlink(),
                "Invalid legacy state directory")
    undo.callback(restart_previous, old_unit.name, True, True)
    system("disable", "--now", old_unit.name)
    for src, dst, _ in moves:
        src.rename(dst)
        undo.callback(dst.rename, src)
    for name in ("previous-script", "switched"):
        if (old / name).exists():
            change(undo, BASE / name, regular(old / name))
    for path in [*tracked, old_app, BIN / OLD, old_drop, old_unit]:
        change(undo, path)
    (BIN / OLD).symlink_to(NEW)
    undo.callback((BIN / OLD).unlink)
    undo.callback(set_plugin, "workspacerestoreEnabled", "true")
    set_plugin("workspacerestoreEnabled", "absent")


def install(undo, migrate):
    """Use migrate to select a legacy move or an install/refresh. Return nothing on success.

    Validate ABI and ownership before deploying files. Record reversals on undo before
    changing keys or activating the helper. Propagate errors to the transaction boundary.
    """
    require(run("dpkg-query", "-W", "-f=${Version}", "kwin-wayland").startswith("4:6.6.7-")
            and os.getenv("XDG_SESSION_TYPE") == "wayland", "Requires KWin Wayland 6.6.7")
    for item in (BUILD / (NEW + "-service"), BUILD / BRIDGE, BUILD / PANEL):
        require(item.is_file() and "not found" not in run("ldd", item), f"Missing build or dependency: {item}")
    if not migrate:
        absent(UNITS / (OLD + ".service"))
        if BASE.exists():
            refresh(undo)
            return
    for path in [BASE, *program_files(), CONFIG, STATE]:
        absent(path)
    require(plugin("kworkspacerecallEnabled") == "absent", "Existing KWin setting")
    previous = plugin("rememberwindowpositionsEnabled")
    require(previous in ("true", "false"), "Unknown previous script state")
    if migrate:
        retire_legacy(undo)
    else:
        undo.callback(system, "daemon-reload")
        change(undo, BASE / "previous-script", (previous + "\n").encode())
    for relative in (BRIDGE, PANEL):
        change(undo, BASE / "plugins" / relative, (BUILD / relative).read_bytes())
    change(undo, BASE / (NEW + "-service"), (BUILD / (NEW + "-service")).read_bytes(), 0o700)
    change(undo, UNIT, (PACKAGE / UNIT.name).read_bytes())
    change(undo, APP, desktop())
    run("desktop-file-validate", APP)
    discovery(undo)
    undo.callback(set_plugin, "kworkspacerecallEnabled", "absent")
    set_plugin("kworkspacerecallEnabled", "true")
    system("daemon-reload")
    undo.callback(system, "disable", "--now", SERVICE)
    system("enable", "--now", SERVICE)
    system("is-active", "--quiet", SERVICE)
    result = run("qdbus6", "org.kde.KWorkspaceRecall", "/KWorkspaceRecall", "org.kde.KWorkspaceRecall1.Status")
    require(not json.loads(result)["error"], "Service storage error")
    require(plugin("kworkspacerecallEnabled") == "true", "Startup key did not persist")
    if migrate:
        require(plugin("workspacerestoreEnabled") == "absent", "Old key still present")


def remove(undo):
    """Stop this helper and remove verified files and our key. Return nothing or raise with recovery on undo.

    Keep saved data, preferences, user shortcuts and other providers' files intact.
    """
    check_inventory()
    for marker, allowed in (("switched", (b"",)), ("previous-script", (b"true", b"false"))):
        path = BASE / marker
        if os.path.lexists(path):
            require(regular(path).strip() in allowed, f"Custom marker retained: {path}")
    key = plugin("kworkspacerecallEnabled")
    enabled = system("show", SERVICE, "-p", "UnitFileState", "--value") == "enabled"
    active = system("show", SERVICE, "-p", "ActiveState", "--value") == "active"
    undo.callback(restart_previous, SERVICE, enabled, active)
    system("disable", "--now", SERVICE)
    undo.callback(set_plugin, "kworkspacerecallEnabled", key)
    set_plugin("kworkspacerecallEnabled", "absent")
    for path in [*program_files(), MANIFEST, BASE / "previous-script", BASE / "switched"]:
        if path.exists():
            change(undo, path)
    alias = BIN / OLD
    if alias.is_symlink() and os.readlink(alias) == NEW:
        alias.unlink()
        undo.callback(alias.symlink_to, NEW)
    system("daemon-reload")


def interrupt(signum, frame):
    """Abort on a termination signal so the transaction can unwind. The Python frame is unused."""
    raise InterruptedError(f"Interrupted by signal {signum}")


def main(action):
    """Run install, migrate or remove under a private umask with isolated Qt settings.

    Print the outcome and return None on success. Propagate errors after compensating changes.
    """
    os.umask(0o077)
    os.environ["QT_QPA_PLATFORM"] = "offscreen"
    os.environ.pop("QT_PLUGIN_PATH", None)
    signal.signal(signal.SIGTERM, interrupt)
    require(action in ("install", "migrate", "remove"), "Invalid installation action")
    if action == "migrate":
        require(not (LIB / OLD).is_symlink(), "Unexpected legacy program link")
    require(not BASE.is_symlink() and not (BASE / "plugins").is_symlink(), "Unexpected installation link")
    for path in program_files():
        require(not any(p.is_symlink() for p in path.parents if HOME in p.parents and p.is_relative_to(BASE)),
                "Unexpected link in private program tree")
    with ExitStack() as undo:
        if action == "remove":
            remove(undo)
        else:
            install(undo, action == "migrate")
        undo.pop_all()
    if action in ("remove", "migrate"):
        base = BASE if action == "remove" else LIB / OLD
        for directory in ("plugins/plasma/kcms/systemsettings", "plugins/plasma/kcms", "plugins/plasma",
                          "plugins/kwin/plugins", "plugins/kwin", "plugins", ""):
            remove_empty(base / directory)
    print("KWorkspaceRecall", action, "complete. KWin was not restarted.")


if __name__ == "__main__":
    try:
        main(sys.argv[1])
    except (OSError, RuntimeError, ValueError, sp.SubprocessError, KeyboardInterrupt) as error:
        sys.exit(f"KWorkspaceRecall operation failed: {error}")
