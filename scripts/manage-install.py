#!/usr/bin/python3 -I
"""Manage one desktop account after dpkg has installed the system files. Never restart KWin.

All operations run on the invoking thread. Errors propagate to the transaction boundary.
The old manifest only verifies a fixed set of user files. Preferences and SQLite data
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
PRIVATE = Path(__file__).resolve().parent
PREFIX = PRIVATE.parents[1]
NATIVE_UNIT = PREFIX / "lib/systemd/user" / UNIT.name
NATIVE_APP = PREFIX / "share/applications" / APP.name
COMMAND = PREFIX / "bin" / NEW
GATE = PRIVATE / DROP.name
WANT = UNITS / "plasma-workspace.target.wants" / UNIT.name
CLI = BIN / NEW
BRIDGE = Path("kwin/plugins/kworkspacerecall.so")
PANEL = Path("plasma/kcms/systemsettings/kcm_kworkspacerecall.so")
SERVICE = "kworkspacerecall.service"
CONFIG = HOME / ".config/KWorkspaceRecall"
STATE = HOME / ".local/state/kworkspacerecall"
MANAGED = {
    UNIT: "13e3da571c54526a441d7d6441ab68cb107d9305dc77c38ad7a690657c9b2943",
    DROP: "772cde58e078a5e108f694c383ae67c563892040453e17efa9dd5e16e28b8e1b",
    CLI: "9d460c74c0529baa0145177595fa278fadcf779dd60b8ff500eabc4a17c00207",
    BASE / "kwin-plugin-path": "dfd955a04ab248d6ab7d4f23d7c1e6303aba8181d85d484a6146ed43f386ca23",
    BASE / "manage-install.py": "1b1021ec1c17172bd4c3a272b262511671e878b07a47e6f705c91ccd0e38d2ac",
}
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


def desktop():
    """Recreate the 0.1.x desktop entry for verification only. Return bytes or raise on invalid text."""
    launcher = str(BIN / NEW)
    require(not any(c in launcher for c in '\r\n'), "Invalid launcher path")
    for char in ('\\', '"', '`', '$'):
        launcher = launcher.replace(char, '\\' + char)
    launcher = launcher.replace('\\', '\\\\').replace('%', '%%')
    # The current desktop entry evolves independently. Match the exact old installer output.
    return f"""[Desktop Entry]
Type=Application
Name=KWorkspaceRecall
Comment=Review saved placements and configure window matching
Icon=preferences-desktop-virtual
Exec="{launcher}" settings
Categories=Qt;KDE;Settings;DesktopSettings;
Actions=Test;

[Desktop Action Test]
Name=Start restore test at next login
Exec="{launcher}" gui-test
""".encode()


def verify_link(path, target):
    """Accept an absent path or the expected symbolic link. Return its presence or raise without writes."""
    if not os.path.lexists(path):
        return False
    require(path.is_symlink() and os.readlink(path) == str(target), f"Preserving custom link: {path}")
    return True


def swap_link(undo, path, target):
    """Change a validated symlink to target or remove it for None. Return nothing. Register reversal on undo."""
    if path.is_symlink():
        old = os.readlink(path)
        path.unlink()
        undo.callback(path.symlink_to, old)
    if target is not None:
        path.symlink_to(target)
        undo.callback(path.unlink)


def verify_previous(plugins):
    """Check the 0.1.1 or 0.1.2 user files against known releases. Return owned paths or raise before writes."""
    require(digest(UNIT) == MANAGED[UNIT] and regular(APP) == desktop(), "Edited service or desktop entry")
    if os.path.lexists(MANIFEST):
        files = program_files()
        expected = {str(p.relative_to(HOME)): digest(p) for p in files}
        require(json.loads(regular(MANIFEST)) == expected, "Edited installation detected")
        for path, fingerprint in MANAGED.items():
            require(digest(path) == fingerprint, f"Unrecognized release file: {path}")
        files.append(MANIFEST)
    else:
        known_release(DROP)
        known_release(CLI)
        absent(BASE / "kwin-plugin-path")
        absent(BASE / "manage-install.py")
        files = [UNIT, DROP, CLI, APP]
        # This older release has no manifest. Only retire exact matches of the unchanged engines.
        for relative in (BRIDGE, PANEL):
            path = BASE / "plugins" / relative
            require(regular(path) == (plugins / relative).read_bytes(), f"Unknown module: {relative}")
            files.append(path)
        service = BASE / (NEW + "-service")
        require(regular(service) == (PRIVATE / service.name).read_bytes(), "Unknown service binary")
        files.append(service)
    for name, allowed in (("switched", (b"",)), ("previous-script", (b"true", b"false"))):
        marker = BASE / name
        if os.path.lexists(marker):
            require(regular(marker).strip() in allowed, f"Custom marker retained: {marker}")
            files.append(marker)
    return files


def reload_native():
    """Reload the user manager and verify the selected service. Return None or raise on a shadowed unit."""
    system("daemon-reload")
    actual = system("show", SERVICE, "-p", "FragmentPath", "--value")
    require(actual == str(NATIVE_UNIT), "Packaged user service is shadowed")


def switch_to_package(undo, plugins):
    """Retire verified private files, pointing existing shortcuts and enablement at the package.

    Use plugins as the installed Qt root for release checks. Never cycle the helper or change
    any KWin key. Return None on success and propagate failures to the caller's undo stack.
    """
    files = verify_previous(plugins)
    enabled = verify_link(WANT, UNIT)
    undo.callback(system, "daemon-reload")
    change(undo, DROP, GATE.read_bytes())
    if enabled:
        swap_link(undo, WANT, NATIVE_UNIT)
    for path in files:
        if path != DROP:
            change(undo, path)
    # Older shortcuts may contain a full ~/.local/bin path. Preserve their targets.
    swap_link(undo, CLI, COMMAND)
    reload_native()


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
    for path in [*tracked, old_app, BIN / OLD, old_drop, old_unit]:
        change(undo, path)
    swap_link(undo, CLI, COMMAND)
    (BIN / OLD).symlink_to(NEW)
    undo.callback((BIN / OLD).unlink)
    undo.callback(set_plugin, "workspacerestoreEnabled", "true")
    set_plugin("workspacerestoreEnabled", "absent")


def packaged_plugins():
    """Verify the configured package and its Qt files. Return the multiarch root or raise without mutations."""
    require(run("dpkg-query", "-W", "-f=${Status}", NEW) == "install ok installed",
            "Install the KWorkspaceRecall Debian package first")
    require(run("dpkg-query", "-W", "-f=${Version}", "kwin-wayland").startswith("4:6.6.7-")
            and os.getenv("XDG_SESSION_TYPE") == "wayland", "Requires KWin Wayland 6.6.7")
    paths = list((PREFIX / "lib").glob("*/qt6/plugins/" + str(BRIDGE)))
    require(len(paths) == 1, "Missing or ambiguous packaged KWin module")
    plugins = paths[0].parents[2]
    for item in (COMMAND, NATIVE_UNIT, NATIVE_APP, GATE, PRIVATE / (NEW + "-service"),
                 plugins / BRIDGE, plugins / PANEL):
        require(item.is_file() and not item.is_symlink(), f"Missing package file: {item}")
    return plugins


def activate(undo, action):
    """Enable a new account or migrate a known installation. Return None or raise to unwind via undo.

    Keep existing preferences and service enablement on a 0.1.1/0.1.2 upgrade or refresh.
    Only fresh activation and the original 0.1.0 rename start a new helper.
    """
    plugins = packaged_plugins()
    legacy = UNITS / (OLD + ".service")
    if os.path.lexists(legacy):
        require(action == "migrate", "Use the migrate command for Workspace Restore")
        for path in [BASE, *program_files(), WANT]:
            absent(path)
        require(plugin("kworkspacerecallEnabled") == "absent", "Existing KWin setting")
        retire_legacy(undo)
    elif os.path.lexists(UNIT) or os.path.lexists(MANIFEST):
        switch_to_package(undo, plugins)
        return
    elif os.path.lexists(DROP):
        require(regular(DROP) == GATE.read_bytes(), "Custom KWin drop-in retained")
        absent(APP)
        verify_link(CLI, COMMAND)
        verify_link(WANT, NATIVE_UNIT)
        reload_native()
        return
    else:
        require(action == "enable", "No recognized user installation to migrate")
        for path in (CLI, APP, WANT, BASE / "plugins", BASE / "kwin-plugin-path"):
            absent(path)
        require(plugin("kworkspacerecallEnabled") == "absent", "Existing KWin setting")
        undo.callback(system, "daemon-reload")
    change(undo, DROP, GATE.read_bytes())
    undo.callback(set_plugin, "kworkspacerecallEnabled", "absent")
    set_plugin("kworkspacerecallEnabled", "true")
    reload_native()
    undo.callback(system, "disable", "--now", SERVICE)
    system("enable", "--now", SERVICE)
    system("is-active", "--quiet", SERVICE)
    summary = run("qdbus6", "org.kde.KWorkspaceRecall", "/KWorkspaceRecall", "org.kde.KWorkspaceRecall1.Status")
    require(not json.loads(summary)["error"], "Service storage error")
    require(plugin("kworkspacerecallEnabled") == "true", "Startup key did not persist")


def remove(undo):
    """Deactivate this account only. Preserve package and saved data. Return None or raise for rollback on undo."""
    absent(UNIT)
    if not os.path.lexists(DROP):
        # The package may still be installed after a per-account disable. Never infer ownership
        # from another installation's KWin key or from a differently managed service.
        absent(WANT)
        require(plugin("kworkspacerecallEnabled") == "absent", "Unrecognized KWin activation")
        return
    require(regular(DROP) == GATE.read_bytes(), "Custom KWin drop-in retained")
    enabled = verify_link(WANT, NATIVE_UNIT)
    alias = BIN / OLD
    compat = verify_link(CLI, COMMAND)
    key = plugin("kworkspacerecallEnabled")
    reload_native()
    active = system("show", SERVICE, "-p", "ActiveState", "--value") == "active"
    undo.callback(restart_previous, SERVICE, enabled, active)
    system("disable", "--now", SERVICE)
    if key != "absent":
        undo.callback(set_plugin, "kworkspacerecallEnabled", key)
        set_plugin("kworkspacerecallEnabled", "absent")
    if compat:
        if alias.is_symlink() and os.readlink(alias) == NEW:
            swap_link(undo, alias, None)
        swap_link(undo, CLI, None)
    change(undo, DROP)
    system("daemon-reload")


def uninstall(undo):
    """Remove one native package after reviewing APT's plan. Run synchronously as the desktop user.

    The caller owns the undo stack. Restore activation if APT refuses or fails while the
    package is still installed. Never erase history, edit other users or request autoremove.
    """
    require(os.geteuid() != 0, "Run as your desktop user without sudo")
    plan = run("apt-get", "--simulate", "--no-auto-remove", "remove", NEW)
    removals = [line.split()[1].split(":")[0] for line in plan.splitlines() if line.startswith("Remv ")]
    require(removals == [NEW], "APT did not propose removing only KWorkspaceRecall")
    print(plan, flush=True)
    require(input("Remove KWorkspaceRecall for all users and keep saved layouts? [y/N] ").strip().lower()
            in ("y", "yes"), "Cancelled without removing any files")
    sp.run(["sudo", "-v"], check=True)
    remove(undo)
    result = sp.run(["sudo", "apt-get", "--no-auto-remove", "remove", NEW])
    installed = sp.run(["dpkg-query", "-W", "-f=${Status}", NEW], text=True, capture_output=True)
    if installed.returncode == 0 and installed.stdout.strip() == "install ok installed":
        raise RuntimeError("Package remains installed. Restoring account activation")
    # APT may have removed the package even when a later trigger failed. Do not point at missing files.
    undo.pop_all()
    result.check_returncode()
    system("daemon-reload")
    print("Saved layouts and preferences retained. Sign out when convenient to unload the plugin.")


def interrupt(signum, frame):
    """Abort on a termination signal so the transaction can unwind. The Python frame is unused."""
    raise InterruptedError(f"Interrupted by signal {signum}")


def main(action):
    """Run activation, migration, deactivation or removal under a private umask with isolated Qt settings.

    Print the outcome and return None on success. Propagate errors after compensating changes.
    """
    os.umask(0o077)
    os.environ["QT_QPA_PLATFORM"] = "offscreen"
    signal.signal(signal.SIGTERM, interrupt)
    require(action in ("enable", "migrate", "disable", "uninstall", "rollback"), "Invalid installation action")
    if action == "migrate":
        require(not (LIB / OLD).is_symlink(), "Unexpected legacy program link")
    require(not BASE.is_symlink() and not (BASE / "plugins").is_symlink(), "Unexpected installation link")
    for path in program_files():
        require(not any(p.is_symlink() for p in path.parents if HOME in p.parents and p.is_relative_to(BASE)),
                "Unexpected link in private program tree")
    # Only prune directories belonging to the installation verified and retired below.
    retired = None
    if action in ("enable", "migrate"):
        if os.path.lexists(UNITS / (OLD + ".service")):
            retired = LIB / OLD
        elif os.path.lexists(UNIT):
            retired = BASE
    with ExitStack() as undo:
        if action == "uninstall":
            uninstall(undo)
        elif action in ("disable", "rollback"):
            remove(undo)
        else:
            activate(undo, action)
        undo.pop_all()
    if retired is not None:
        for directory in ("plugins/plasma/kcms/systemsettings", "plugins/plasma/kcms", "plugins/plasma",
                          "plugins/kwin/plugins", "plugins/kwin", "plugins", ""):
            remove_empty(retired / directory)
    print("KWorkspaceRecall", action, "complete. KWin was not restarted.")


if __name__ == "__main__":
    try:
        require(len(sys.argv) == 2, "Specify enable, migrate, disable or uninstall")
        main(sys.argv[1])
    except (OSError, RuntimeError, ValueError, sp.SubprocessError, KeyboardInterrupt, EOFError) as error:
        sys.exit(f"KWorkspaceRecall operation failed: {error}")
