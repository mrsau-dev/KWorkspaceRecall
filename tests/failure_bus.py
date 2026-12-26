"""Expose one failed synthetic launch on the disposable lab bus. Never contact systemd on the host."""
import os
from pathlib import Path
import sys

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

HOME = Path(os.environ["WR_PRIVATE"])
assert HOME == Path.home() and HOME.name.startswith("kwr-lab-")
assert Path(os.environ["XDG_RUNTIME_DIR"]) == HOME/"runtime"
SERVICE = "org.freedesktop.systemd1"
ROOT = "/org/freedesktop/systemd1"
PROPS = dbus.PROPERTIES_IFACE
NAME = "app-synthetic@"+"a"*32+".service"
DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
owner = dbus.service.BusName(SERVICE, bus, do_not_queue=True)
loop = GLib.MainLoop()
started = int(sys.argv[1])


class Manager(dbus.service.Object):
    """Supply just the two queries required by the read-only scanner on the GLib thread."""

    @dbus.service.method(SERVICE+".Manager", in_signature="s", out_signature="o")
    def GetUnit(self, name):
        """Map a known session service to the fixture object or raise for unexpected callers."""
        assert name in ("kworkspacerecall.service", "plasma-restoresession.service")
        return ROOT+"/test"

    @dbus.service.method(SERVICE+".Manager", in_signature="asas", out_signature="a(ssssssouso)")
    def ListUnitsByPatterns(self, states, names):
        """Return the failed launch record for the private scanner. No process is created."""
        if os.getenv("WR_MISSING"):
            GLib.idle_add(loop.quit)
            return []
        return [(NAME,"synthetic","loaded","failed","failed","",ROOT+"/test",0,"","/")]


class Unit(dbus.service.Object):
    """Serve systemd properties for one actual failed fixture launch. No host units are accessed."""

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, interface, key):
        """Return one synthetic unit property or raise on an unrecognized key."""
        if key=="SourcePath":
            return str(HOME/".local/share/applications/synthetic.desktop")
        if key=="ActiveState":
            return "inactive"
        assert key=="ExecMainStartTimestampMonotonic"
        return dbus.UInt64(started)

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        """Report the failed command and release the stand-in before KDE starts the retry."""
        if interface==SERVICE+".Unit":
            return {"ActiveState":"failed","Transient":True}
        assert interface==SERVICE+".Service"
        GLib.idle_add(loop.quit)
        return {"Result":"exit-code","ExecMainStatus":16,"ExecMainCode":1,
                "ExecMainStartTimestampMonotonic":dbus.UInt64(started),
                "ExecMainExitTimestampMonotonic":dbus.UInt64(started+1000)}


manager=Manager(owner,ROOT)
unit=Unit(owner,ROOT+"/test")
(HOME/"test-bus-ready").touch()
loop.run()
