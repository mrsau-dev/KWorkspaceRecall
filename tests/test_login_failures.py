"""Check launch provenance and desktop entry validation without starting applications."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import login_failures as retry


class FailureTest(unittest.TestCase):
    """Use disposable metadata only. Any unexpected system or launcher call fails these cases."""

    def setUp(self):
        """Construct an early failure with a non-special exit code. No real commands or bus calls."""
        self.unit = {"Transient": True, "ActiveState": "failed"}
        self.service = {"Result": "exit-code", "ExecMainCode": 1, "ExecMainStatus": 42,
                        "ExecMainStartTimestampMonotonic": 2_000_000,
                        "ExecMainExitTimestampMonotonic": 3_000_000}
        self.start = 1_000_000
        self.now = 13_000_000

    def test_boundaries(self):
        """Accept a short early failure only. Reject stale, slow, future, clean and signalled exits."""
        self.assertTrue(retry.eligible(self.unit,self.service,self.start,self.now))
        for field, value in (("Transient",False), ("ActiveState","active")):
            self.assertFalse(retry.eligible({**self.unit,field:value},self.service,self.start,self.now))
        for field, value in (("ExecMainCode",2), ("ExecMainStatus",0), ("Result","success"),
                             ("ExecMainStartTimestampMonotonic",500_000),
                             ("ExecMainExitTimestampMonotonic",10_000_000),
                             ("ExecMainExitTimestampMonotonic",14_000_000)):
            self.assertFalse(retry.eligible(self.unit,{**self.service,field:value},self.start,self.now))
        self.assertFalse(retry.eligible(self.unit,self.service,0,self.now))

    def test_desktop(self):
        """Use temporary XDG launchers. Never execute them. Reject terminal, hidden and noninstalled files."""
        with tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, XDG_DATA_HOME=temp):
            apps=Path(temp)/"applications"
            apps.mkdir()
            for name, flags in (("eligible",""), ("terminal","Terminal=true"),
                                ("private","NoDisplay=true"), ("hidden","Hidden=true")):
                file=apps/("org.example."+name+".desktop")
                file.write_text("[Desktop Entry]\nName=Fixture\nType=Application\nExec=/bin/true\n"
                                "StartupWMClass=unrelated-class\n"+flags+"\n")
                expected = {"id":"org.example.eligible","class":"unrelated-class"} if not flags else None
                self.assertEqual(retry.desktop(str(file)),expected)
            self.assertIsNone(retry.desktop("org.example.eligible.desktop"))
            self.assertIsNone(retry.desktop(str(Path(temp)/"org.example.eligible.desktop")))
            self.assertIsNone(retry.desktop(str(apps/"--option.desktop")))

    def test_session(self):
        """Reject stale or restarted helpers, and suppress an old failure after a later successful start."""
        with patch.object(retry.dbus, "Interface") as interface, patch.object(retry,"property_reader") as read, \
             patch.object(retry.time,"monotonic_ns",return_value=self.now*1000), \
             patch.object(retry,"desktop",return_value={"id":"org.example.other","class":"fixture"}):
            manager=interface.return_value
            bus=unittest.mock.Mock()
            props=read.return_value
            first=("app-launch@"+"a"*32+".service","","","failed","","","/failed")
            second=("app-launch@"+"b"*32+".service","","","active","","","/active")
            manager.ListUnitsByPatterns.return_value=[first]
            props.Get.side_effect=[2_000_000,1_000_000]
            self.assertEqual(retry.probe(bus),[])
            with patch.object(retry.time,"monotonic_ns",return_value=45_000_000_000):
                props.Get.side_effect=[1_000_000,1_000_000]
                self.assertEqual(retry.probe(bus),[])
            props.Get.side_effect=[self.start,self.start,"/file.desktop",2_000_000]
            props.GetAll.side_effect=[self.unit,self.service]
            self.assertEqual(len(retry.probe(bus)),1)
            manager.ListUnitsByPatterns.return_value=[second,first]
            props.Get.side_effect=[self.start,self.start,"/file.desktop",5_000_000,"/file.desktop",2_000_000]
            self.assertEqual(retry.probe(bus),[])

    def test_skipped_probe(self):
        """Exercise active scopes, failure opt-out and unavailable session state with synthetic units."""
        with patch.object(retry.dbus, "Interface") as interface, patch.object(retry,"property_reader") as read, \
             patch.object(retry.time,"monotonic_ns",return_value=self.now*1000), \
             patch.object(retry,"missing_apps",return_value=[]) as missing:
            manager = interface.return_value
            bus = unittest.mock.Mock()
            props = read.return_value
            approved = ["org.example.fixture"]
            manager.ListUnitsByPatterns.return_value = [
                ("app-kde-org.example.fixture-123.scope", "", "", "active", "", "", "/scope")]
            props.Get.side_effect = [self.start, self.start, "inactive", ""]
            self.assertEqual(retry.probe(bus, approved, False), [])
            self.assertIn(approved[0], missing.call_args.args[1])
            manager.ListUnitsByPatterns.return_value = []
            props.Get.side_effect = [self.start, self.start, "activating"]
            self.assertEqual(retry.probe(bus, approved, False), [])
            self.assertFalse(missing.call_args.args[0])
            props.GetAll.assert_not_called()

    def test_missing(self):
        """Approve an installed launcher only once. Skip attempted, unapproved and ambiguous IDs."""
        with tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, XDG_DATA_HOME=temp):
            apps = Path(temp)/"applications"
            apps.mkdir()
            info = []
            for name in ("first", "second"):
                path = apps/("org.example."+name+".desktop")
                path.write_text("[Desktop Entry]\nName=Test\nType=Application\nExec=/bin/true\n"
                                "StartupWMClass=org.example.Shared\n")
                info.append(retry.GioUnix.DesktopAppInfo.new_from_filename(str(path)))
            # GLib caches XDG_DATA_HOME across tests. Supply this case's filename index explicitly.
            index = {Path(entry.get_filename()).name: entry for entry in info}
            with patch.object(retry.Gio.AppInfo, "get_all", return_value=info), \
                 patch.object(retry.GioUnix.DesktopAppInfo, "new", side_effect=index.get):
                self.assertFalse(retry.missing_apps([], set()))
                self.assertFalse(retry.missing_apps(["org.example.shared"], set()))
                self.assertFalse(retry.missing_apps(["org.example.first"], {"org.example.shared"}))
                self.assertEqual(retry.missing_apps(["org.example.first"], set()), [
                    {"id":"org.example.first", "class":"org.example.Shared", "kind":"missing"}])


if __name__=="__main__":
    unittest.main()
