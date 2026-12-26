"""Exercise packaging and rollback only in throwaway homes. Real user service execution is tested separately."""
import os
from pathlib import Path
import sqlite3
import stat
import subprocess as sp
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "builddir"
HOOK = ROOT / "scripts/kwin-plugin-path"
OLD = "workspace-restore"
NEW = "kworkspacerecall"
LEGACY = "c896891"
PREVIOUS = "d13e801"


def released(revision, file):
    """Read a historical project fixture from local Git. Fail if the specified revision cannot be read."""
    return sp.check_output(["git", "show", revision + ":" + file], cwd=ROOT)


def write(path, content, mode=0o600):
    """Create a temporary fixture file and ancestors, set mode and return its path. Propagate filesystem failures."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content if isinstance(content, bytes) else content.encode())
    path.chmod(mode)
    return path


def files(root):
    """Return a snapshot of regular fixture data for equality assertions. Ignore transaction logs and symlinks."""
    return {p.relative_to(root): p.read_bytes() for p in root.rglob("*")
            if p.is_file() and not p.is_symlink() and p.name not in ("calls", "injected")}


class DiscoveryTest(unittest.TestCase):
    """Synchronous installer checks. The test shell has no access to a desktop or a real manager socket."""

    def setUp(self):
        """Prepare isolated HOME, executable shims and inert peer drop-in. Fail on setup errors and register cleanup."""
        tmp = tempfile.TemporaryDirectory(prefix="recall test ")
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        shim = self.home / "shim"
        self.env = dict(HOME=str(self.home), PATH=f"{shim}:/usr/bin", XDG_SESSION_TYPE="wayland",
                        LANG="C.UTF-8", XDG_RUNTIME_DIR=str(self.home), QT_QPA_PLATFORM="offscreen",
                        DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent-kwr-bus", QT_PLUGIN_PATH="/foreign")
        self.units = self.home / ".config/systemd/user"
        self.drops = self.units / "plasma-kwin_wayland.service.d"
        self.base = self.home / ".local/lib" / NEW
        self.bin = self.home / ".local/bin"
        self.launcher = self.bin / NEW
        self.hook = self.base / "kwin-plugin-path"
        self.conf = self.drops / (NEW + ".conf")
        self.peer = write(self.drops / "00-test-peer.conf", "[Service]\nEnvironment=QT_PLUGIN_PATH=/provider\n")
        self.kw = write(self.home / ".config/kwinrc",
                        "[Plugins]\notherEnabled=true\nrememberwindowpositionsEnabled=true\n")
        self.calls = self.home / "calls"
        write(shim / "systemctl", """#!/bin/sh
echo "$*" >> "$HOME/calls"
case "$2" in
    show-environment) echo QT_PLUGIN_PATH=/inherited ;;
    show) case "$*" in
        *ActiveState*) echo active ;;
        *UnitFileState*) echo enabled ;;
        *) echo QT_PLUGIN_PATH=/provider ;;
    esac ;;
esac
if [ "$2" = "$INJECT_FAILURE" ] && [ ! -e "$HOME/injected" ]; then touch "$HOME/injected"; exit 11; fi
""", 0o700)
        write(shim / "dpkg-query", "#!/bin/sh\necho 4:6.6.7-0ubuntu0.1\n", 0o700)
        write(shim / "kcmshell6", '#!/bin/sh\nprintf "%s" "$QT_PLUGIN_PATH"\n', 0o700)
        write(shim / "qdbus6", """#!/bin/sh
case "$*" in
    *LoadedPlugins*) echo anotherplugin ;;
    *Status*) echo '{"error":false}' ;;
esac
""", 0o700)

    def invoke(self, *args, ok=True, **overrides):
        """Run literal argv in the fixture, assert expected success/failure and return captured stdout. Bound runtime."""
        result = sp.run(args, cwd=ROOT, env={**self.env, **overrides}, text=True, timeout=15,
                        stdout=sp.PIPE, stderr=sp.PIPE)
        self.assertEqual(result.returncode == 0, ok, result.stderr + result.stdout)
        return result.stdout

    def history(self, old=False):
        """Create synthetic SQLite and settings fixtures. Return their paths for byte-preservation checks."""
        cfg = "WorkspaceRestore" if old else "KWorkspaceRecall"
        data = OLD if old else NEW
        prefs = write(self.home / ".config" / cfg / "Service.conf",
                      "[General]\nAutomatic=true\nHints=synthetic\nWaitMs=1021\n")
        db = write(self.home / ".local/state" / data / "history.db", b"")
        with sqlite3.connect(db) as connection:
            connection.execute("CREATE TABLE fixture(label TEXT)")
            connection.execute("INSERT INTO fixture VALUES('test layout')")
        connection.close()
        return db, prefs

    def test_path(self):
        """Round-trip awkward characters, reject line breaks and verify private atomic replacement. Fail on mismatch."""
        home = str(self.home) + """/space \"quote'\\some"""
        root = home + "/.local/lib/kworkspacerecall/plugins"
        dest = self.home / "kworkspacerecall-kwin.env"
        for value, expected in [("", root), (":/a::/b:", "/a:/b:" + root),
                                (root + ":/a:" + root, "/a:" + root)]:
            write(dest, "stale", 0o644)
            with dest.open() as before:
                self.invoke(HOOK, dest, HOME=home, QT_PLUGIN_PATH=value)
                self.assertEqual(before.read(), "stale")
            self.assertEqual(stat.S_IMODE(dest.stat().st_mode), 0o600)
            escaped = expected.replace("\\", "\\\\").replace('"', '\\"')
            self.assertEqual(dest.read_text(), f'QT_PLUGIN_PATH="{escaped}"\n')
        dest.unlink()
        for sep in ("\n", "\r"):
            self.invoke(HOOK, dest, QT_PLUGIN_PATH="a" + sep + "INJECT=1", ok=False)
            self.invoke(HOOK, "--settings", HOME=home + sep, ok=False)
            self.assertFalse(dest.exists())

    def test_install_refresh_remove(self):
        """Install twice, retain active preferences and peer files, then remove in each order. Fail on drift."""
        self.invoke("scripts/install-user.sh")
        db, prefs = self.history()
        write(self.base / "switched", "")
        self.kw.write_text(self.kw.read_text().replace("positionsEnabled=true", "positionsEnabled=false"))
        shortcut = write(self.home / ".config/kglobalshortcutsrc", "[fixture]\nkey=Test\n")
        before = files(self.home)
        self.calls.unlink()
        self.invoke("scripts/install-user.sh")
        self.assertEqual(self.calls.read_text(), "--user daemon-reload\n")
        self.assertEqual(files(self.home), before)
        own = str(self.base / "plugins")
        inherited = """/quote' \\a:/with"space"""
        self.assertEqual(self.invoke(self.launcher, "settings", QT_PLUGIN_PATH=f":{own}:{inherited}::{own}"),
                         inherited + ":" + own)
        if getattr(self, "peer_first", False):
            self.peer.unlink()
        foreign = write(self.base / "unowned", "keep")
        self.invoke(self.launcher, "rollback")
        for path in (db, prefs, shortcut):
            self.assertEqual(path.read_bytes(), before[path.relative_to(self.home)])
        self.assertEqual(foreign.read_text(), "keep")
        self.assertFalse(self.hook.exists() or self.conf.exists())
        self.assertEqual(self.peer.exists(), not getattr(self, "peer_first", False))
        self.assertIn("rememberwindowpositionsEnabled=false", self.kw.read_text())
        self.assertNotIn("kworkspacerecallEnabled", self.kw.read_text())

    def test_peer_first(self):
        """Remove only a synthetic peer before rollback. Reuse the same ownership and preference assertions."""
        self.peer_first = True
        self.test_install_refresh_remove()

    def test_install_failure(self):
        """Inject an activation failure. All preexisting files must survive and retry must work."""
        before = files(self.home)
        self.invoke("scripts/install-user.sh", INJECT_FAILURE="enable", ok=False)
        self.assertEqual(files(self.home), before)
        self.invoke("scripts/install-user.sh")

    def test_failed_removal(self):
        """Inject a failed reload during removal. Expect the verified files and enabled service to return."""
        self.invoke("scripts/install-user.sh")
        self.history()
        before = files(self.home)
        self.invoke(self.launcher, "rollback", INJECT_FAILURE="daemon-reload", ok=False)
        self.assertEqual(files(self.home), before)
        self.assertIn("--user start kworkspacerecall.service", self.calls.read_text())
        self.invoke(self.launcher, "rollback")
        self.assertTrue(self.peer.exists())

    def test_custom(self):
        """A custom drop-in or user unit must prevent both refresh and removal before any service change."""
        self.invoke("scripts/install-user.sh")
        for file in (self.conf, self.units / (NEW + ".service"), self.launcher, self.hook):
            data = file.read_bytes()
            file.write_bytes(data + b"\n# keep me\n")
            self.calls.unlink(missing_ok=True)
            before = files(self.home)
            self.invoke("scripts/install-user.sh", ok=False)
            self.invoke(self.launcher, "rollback", ok=False)
            self.assertEqual(before, files(self.home))
            self.assertFalse(self.calls.exists())
            file.write_bytes(data)

    @unittest.skipUnless((ROOT / ".git").exists(), "historical files require local Git history")
    def test_static_upgrade(self):
        """Recreate 0.1.1 from the original files. Reject custom edits and recover from a failed reload."""
        self.invoke("scripts/install-user.sh")
        self.history()
        self.hook.unlink()
        for name in ("manage-install.py", "installed.json"):
            (self.base / name).unlink()
        self.launcher.write_bytes(released(PREVIOUS, "scripts/kworkspacerecall"))
        static = released(PREVIOUS, "packaging/kworkspacerecall.conf")
        self.conf.write_bytes(static + b"# custom\n")
        before = files(self.home)
        self.invoke("scripts/install-user.sh", ok=False)
        self.assertEqual(files(self.home), before)
        self.conf.write_bytes(static)
        before = files(self.home)
        self.invoke("scripts/install-user.sh", INJECT_FAILURE="daemon-reload", ok=False)
        self.assertEqual(files(self.home), before)
        self.invoke("scripts/install-user.sh")
        self.assertEqual(self.conf.read_bytes(), (ROOT / "packaging/kworkspacerecall.conf").read_bytes())
        self.assertTrue(self.hook.exists())

    @unittest.skipUnless((ROOT / ".git").exists(), "historical files require local Git history")
    def test_legacy(self):
        """Migrate real 0.1.0 metadata and synthetic data. Inject failure and verify restoration before retry."""
        old = self.home / ".local/lib" / OLD
        self.kw.write_text(self.kw.read_text() + "workspacerestoreEnabled=true\n")
        drop = self.drops / (OLD + ".conf")
        write(drop, released(LEGACY, "packaging/workspace-restore.conf"))
        write(self.units / (OLD + ".service"), released(LEGACY, "packaging/workspace-restore.service"))
        write(self.bin / OLD, released(LEGACY, "scripts/workspace-restore"), 0o700)
        desktop = released(LEGACY, "packaging/org.kde.WorkspaceRestore.desktop").decode()
        desktop = desktop.replace("Exec=kcmshell6 kcm_workspacerestore", f'Exec="{self.bin / OLD}" settings')
        desktop += f'Actions=Test;\n\n[Desktop Action Test]\nName=Start restore test at next login\nExec="{self.bin / OLD}" gui-test\n'
        write(self.home / ".local/share/applications/org.kde.WorkspaceRestore.desktop", desktop)
        for name in ("workspace-restore-service", "plugins/kwin/plugins/workspacerestore.so",
                     "plugins/plasma/kcms/systemsettings/kcm_workspacerestore.so", "switched"):
            write(old / name, "" if name=="switched" else "fixture")
        write(old / "previous-script", "false\n")
        db, prefs = self.history(old=True)
        data, settings = db.read_bytes(), prefs.read_bytes()
        original = drop.read_bytes()
        drop.write_bytes(original + b"# edit\n")
        self.invoke("scripts/migrate-user.sh", ok=False)
        self.assertFalse(self.calls.exists())
        drop.write_bytes(original)
        before = files(self.home)
        self.invoke("scripts/migrate-user.sh", INJECT_FAILURE="enable", ok=False)
        self.assertEqual(files(self.home), before)
        self.invoke("scripts/migrate-user.sh")
        self.assertTrue(self.peer.exists() and self.conf.exists() and self.hook.exists())
        self.assertEqual((self.home / ".local/state/kworkspacerecall/history.db").read_bytes(), data)
        self.assertEqual((self.home / ".config/KWorkspaceRecall/Service.conf").read_bytes(), settings)
        self.assertEqual((self.base / "previous-script").read_text(), "false\n")
        self.assertTrue((self.base / "switched").exists())
        self.assertTrue((self.bin / OLD).is_symlink())
        self.invoke(self.launcher, "rollback")
        self.assertFalse((self.bin / OLD).is_symlink())


if __name__ == "__main__":
    unittest.main(verbosity=2)
