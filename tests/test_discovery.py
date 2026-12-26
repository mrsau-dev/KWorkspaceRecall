"""Exercise packaging and rollback only in throwaway homes. Real user service execution is tested separately."""
import os
from pathlib import Path
import sqlite3
import json
from hashlib import sha256
import sys
import subprocess as sp
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(sys.argv.pop(1)) if len(sys.argv) == 2 else ROOT / "builddir"
OLD = "workspace-restore"
NEW = "kworkspacerecall"
LEGACY = "c896891"
PREVIOUS = "d13e801"
HISTORY = (ROOT / ".git").exists() and all(
    sp.run(["git","cat-file","-e",rev+"^{commit}"],cwd=ROOT,stderr=sp.DEVNULL).returncode==0
    for rev in (LEGACY, PREVIOUS, "9e8d84b", "1908c09"))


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
        self.prefix = self.home / "package/usr"
        self.private = self.prefix / "libexec" / NEW
        self.manager = write(self.private / "manage-install.py", (ROOT / "scripts/manage-install.py").read_bytes())
        self.cmd = write(self.prefix / "bin" / NEW, (ROOT / "scripts" / NEW).read_bytes(), 0o700)
        self.gate = write(self.private / (NEW + ".conf"), (ROOT / "packaging/kworkspacerecall.conf").read_bytes())
        self.service = write(self.prefix / "lib/systemd/user/kworkspacerecall.service",
                             (ROOT / "packaging/kworkspacerecall.service").read_bytes())
        self.app = "org.kde.KWorkspaceRecall.desktop"
        write(self.prefix / "share/applications" / self.app, (ROOT / "packaging" / self.app).read_bytes())
        self.env["FRAGMENT"] = str(self.service)
        self.plugin_files = ["kwin/plugins/kworkspacerecall.so", "plasma/kcms/systemsettings/kcm_kworkspacerecall.so"]
        for relative in self.plugin_files:
            write(self.prefix / "lib/mock-arch/qt6/plugins" / relative, (BUILD / relative).read_bytes())
        write(self.private / (NEW + "-service"), (BUILD / (NEW + "-service")).read_bytes())
        self.units = self.home / ".config/systemd/user"
        self.unit = self.units / (NEW + ".service")
        self.want = self.units / "plasma-workspace.target.wants" / self.unit.name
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
        *FragmentPath*) echo "$FRAGMENT" ;;
        *ActiveState*) echo active ;;
        *UnitFileState*) echo enabled ;;
        *) echo QT_PLUGIN_PATH=/provider ;;
    esac ;;
esac
if [ "$2" = "$INJECT_FAILURE" ] && [ ! -e "$HOME/injected" ]; then touch "$HOME/injected"; exit 11; fi
""", 0o700)
        write(shim / "dpkg-query", '#!/bin/sh\ncase "$*" in *kwin-wayland*) echo 4:6.6.7-0ubuntu0.1 ;; *) echo "install ok installed" ;; esac\n', 0o700)
        write(shim / "kcmshell6", '#!/bin/sh\nprintf "%s" "$QT_PLUGIN_PATH"\n', 0o700)
        write(shim / "qdbus6", """#!/bin/sh
case "$*" in
    *LoadedPlugins*) echo anotherplugin ;;
    *Status*) echo '{"error":false}' ;;
esac
""", 0o700)

    def invoke(self, *args, ok=True, answer=None, **overrides):
        """Run literal argv in the fixture, assert expected success/failure and return captured stdout. Bound runtime."""
        result = sp.run(args, cwd=ROOT, env={**self.env, **overrides}, text=True, timeout=15,
                        stdout=sp.PIPE, stderr=sp.PIPE, input=answer)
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

    def account(self, action, **options):
        """Run the staged manager with the given action and options. Return its output or fail the test."""
        return self.invoke("/usr/bin/python3", "-I", self.manager, action, **options)

    def previous(self, revision):
        """Recreate the selected 0.1.x release with matching program files and enabled service. Fail on I/O errors."""
        fileset = [
            write(self.unit, released(revision, "packaging/kworkspacerecall.service")),
            write(self.conf, released(revision, "packaging/kworkspacerecall.conf")),
            write(self.launcher, released(revision, "scripts/kworkspacerecall"), 0o700),
            write(self.base / (NEW + "-service"), (BUILD / (NEW + "-service")).read_bytes(), 0o700),
        ]
        for relative in self.plugin_files:
            fileset.append(write(self.base / "plugins" / relative, (BUILD / relative).read_bytes()))
        desktop = released("1908c09", "packaging/" + self.app).decode().replace(
            "/usr/bin/kworkspacerecall", f'"{self.launcher}"')
        fileset.append(write(self.home / ".local/share/applications" / self.app, desktop))
        self.want.parent.mkdir(parents=True)
        self.want.symlink_to(self.unit)
        (self.bin / OLD).symlink_to(NEW)
        write(self.base / "previous-script", "true\n")
        write(self.base / "switched", "")
        if revision == "9e8d84b":
            for name in ("kwin-plugin-path", "manage-install.py"):
                fileset.append(write(self.base / name, released(revision, "scripts/" + name), 0o700))
            manifest = {str(p.relative_to(self.home)): sha256(p.read_bytes()).hexdigest() for p in fileset}
            write(self.base / "installed.json", json.dumps(manifest))
        self.kw.write_text(self.kw.read_text().replace("positionsEnabled=true", "positionsEnabled=false")
                           + "kworkspacerecallEnabled=true\n")

    def test_package(self):
        """Check shipped service and CLI text and actual inherited launcher environment. Fail on any path dependency."""
        self.assertEqual(self.gate.read_text(), "[Service]\nEnvironment=KWORKSPACERECALL_ARMED=1\n")
        for path in (self.manager, self.cmd, self.service, self.gate):
            self.assertNotIn("QT_PLUGIN_PATH", path.read_text())
        for value in ("", "/other provider:/foreign"):
            self.assertEqual(self.invoke(self.cmd, "settings", QT_PLUGIN_PATH=value), value)
        self.assertIn("ExecStart=/usr/libexec/kworkspacerecall/kworkspacerecall-service", self.service.read_text())

    def test_settings_activation(self):
        """Exercise cancel and confirmation through a fixture launcher. Never activate the real account."""
        launcher = self.cmd.read_text()
        path = "/usr/libexec/kworkspacerecall/manage-install.py"
        self.assertIn(path, launcher)
        # Bind activation to the disposable manager even if the system has the package installed.
        write(self.cmd, launcher.replace(path, '"'+str(self.manager)+'"'), 0o700)
        write(self.home / "shim/kdialog", """#!/bin/sh
case "$1" in
    --yesno) test "$CONFIRM" = yes ;;
    --msgbox) exit 0 ;;
    *) exit 1 ;;
esac
""", 0o700)
        self.invoke(self.cmd, "gui-enable", CONFIRM="no")
        self.assertFalse(self.conf.exists() or self.calls.exists())
        self.invoke(self.cmd, "gui-enable", CONFIRM="yes")
        self.assertEqual(self.conf.read_bytes(), self.gate.read_bytes())
        self.assertIn("rememberwindowpositionsEnabled=true", self.kw.read_text())
        self.assertTrue(self.peer.exists())
        self.assertFalse((self.home / ".config/KWorkspaceRecall/Service.conf").exists())

    def test_uninstall(self):
        """Simulate cancellation, extra removals, APT failure, retry and removal after disable. Never run sudo."""
        shim=self.home/"shim"
        write(shim/"apt-get", """#!/bin/sh
echo 'Remv kworkspacerecall [0.0.0]'
if [ -n "$EXTRA" ]; then echo 'Remv unrelated [1.0]'; fi
""",0o700)
        write(shim/"sudo", """#!/bin/sh
if [ "$1" = -v ]; then exit 0; fi
test "$*" = 'apt-get --no-auto-remove remove kworkspacerecall' || exit 2
if [ -n "$FAIL_APT" ]; then exit 1; fi
touch "$HOME/removed"
""",0o700)
        write(shim/"dpkg-query", (shim/"dpkg-query").read_text().replace(
            "#!/bin/sh", '#!/bin/sh\nif [ -e "$HOME/removed" ]; then exit 1; fi'),0o700)
        self.account("enable")
        db,prefs=self.history()
        original=(db.read_bytes(),prefs.read_bytes(),self.peer.read_bytes())
        self.account("uninstall",answer="n\n",ok=False)
        self.account("uninstall",answer="y\n",EXTRA="1",ok=False)
        self.account("uninstall",answer="y\n",FAIL_APT="1",ok=False)
        self.assertTrue(self.conf.exists() and not (self.home/"removed").exists())
        self.assertIn("kworkspacerecallEnabled=true",self.kw.read_text())
        self.account("disable")
        self.account("uninstall",answer="y\n")
        self.assertFalse(self.conf.exists())
        self.assertTrue((self.home/"removed").exists())
        self.assertEqual(original,(db.read_bytes(),prefs.read_bytes(),self.peer.read_bytes()))

    def test_enable(self):
        """Enable, repeat, deactivate, then enable again with retained data. Assert only expected files change."""
        self.account("enable")
        db, prefs = self.history()
        self.calls.unlink()
        before = files(self.home)
        self.account("enable")
        self.assertEqual(before, files(self.home))
        self.assertNotIn(" start ", self.calls.read_text())
        self.account("rollback")
        self.assertFalse(self.conf.exists())
        self.assertTrue(self.peer.exists() and self.cmd.exists())
        self.assertNotIn("kworkspacerecallEnabled", self.kw.read_text())
        self.account("enable")
        for path in (db, prefs):
            self.assertEqual(path.read_bytes(), before[path.relative_to(self.home)])

    def test_activation_failure(self):
        """Inject failed activation and verify full file rollback before retry. Fail on drift."""
        before = files(self.home)
        self.account("enable", ok=False, INJECT_FAILURE="enable")
        self.assertEqual(before, files(self.home))
        self.account("enable")

    def test_custom(self):
        """Ensure unknown gate contents survive activation, migration and removal with no service operations."""
        write(self.conf, "[Service]\n# User customization\n")
        before = files(self.home)
        for action in ("enable", "migrate", "rollback"):
            self.account(action, ok=False)
            self.assertEqual(before, files(self.home))
        self.assertFalse(self.calls.exists())

    @unittest.skipUnless(HISTORY, "historical fixtures require full Git history")
    def test_managed(self):
        """Migrate 0.1.2 with injected failure, retry and rollback. Assert all opt-ins and other providers survive."""
        self.previous("9e8d84b")
        db, prefs = self.history()
        shortcut = write(self.home / ".config/kglobalshortcutsrc", "[fixture]\nkey=Test\n")
        other = write(self.base / "custom", "retain")
        before = files(self.home)
        self.account("migrate", ok=False, INJECT_FAILURE="daemon-reload")
        self.assertEqual(before, files(self.home))
        self.assertEqual(self.want.readlink(), self.unit)
        self.account("migrate")
        self.assertEqual(self.want.readlink(), self.service)
        self.assertEqual(self.launcher.readlink(), self.cmd)
        self.assertFalse(self.hook.exists() or self.unit.exists() or (self.base / "plugins").exists())
        self.assertEqual(self.conf.read_bytes(), self.gate.read_bytes())
        self.account("enable")
        self.assertEqual(self.kw.read_bytes(), before[self.kw.relative_to(self.home)])
        self.assertFalse(any(action in self.calls.read_text() for action in (" start ", " stop ", " enable ", " disable ")))
        self.account("rollback")
        self.assertFalse(self.launcher.is_symlink() or (self.bin / OLD).is_symlink())
        for path in (db, prefs, shortcut, other, self.peer):
            self.assertEqual(path.read_bytes(), before[path.relative_to(self.home)])
        self.assertIn("rememberwindowpositionsEnabled=false", self.kw.read_text())

    @unittest.skipUnless(HISTORY, "historical fixtures require full Git history")
    def test_edited(self):
        """Alter managed files and service links individually. Migration must fail before writing anything."""
        self.previous("9e8d84b")
        for path in (self.unit, self.launcher, self.hook, self.conf, self.base / "installed.json"):
            original = path.read_bytes()
            path.write_bytes(original + b"# custom\n")
            before = files(self.home)
            self.account("migrate", ok=False)
            self.assertEqual(before, files(self.home))
            path.write_bytes(original)
        self.want.unlink()
        self.want.symlink_to(self.peer)
        self.account("migrate", ok=False)
        self.assertEqual(self.want.readlink(), self.peer)
        self.assertFalse(self.calls.exists())

    @unittest.skipUnless(HISTORY, "historical fixtures require full Git history")
    def test_static(self):
        """Migrate pre-manifest 0.1.1 with service disabled and peer removed. Assert it stays disabled."""
        self.previous(PREVIOUS)
        self.want.unlink()
        self.peer.unlink()
        self.account("enable")
        self.assertFalse(self.want.is_symlink())
        self.assertEqual(self.conf.read_bytes(), self.gate.read_bytes())
        self.account("rollback")
        self.assertFalse(self.peer.exists() or self.conf.exists())

    @unittest.skipUnless(HISTORY, "historical fixtures require full Git history")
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
        self.account("migrate", ok=False)
        self.assertFalse(self.calls.exists())
        drop.write_bytes(original)
        before = files(self.home)
        self.account("migrate", INJECT_FAILURE="enable", ok=False)
        self.assertEqual(files(self.home), before)
        self.account("migrate")
        self.assertTrue(self.peer.exists() and self.conf.exists() and not self.hook.exists())
        self.assertEqual((self.home / ".local/state/kworkspacerecall/history.db").read_bytes(), data)
        self.assertEqual((self.home / ".config/KWorkspaceRecall/Service.conf").read_bytes(), settings)
        self.assertTrue((self.bin / OLD).is_symlink())
        self.account("rollback")
        self.assertFalse((self.bin / OLD).is_symlink())


if __name__ == "__main__":
    unittest.main(verbosity=2)
