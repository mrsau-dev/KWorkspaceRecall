#!/usr/bin/python3 -I
"""Read transient KDE launch failures for this login. No launch, config changes or command-line replay.

The helper runs this probe once in a separate process. Only installed desktop IDs and public
window classes cross stdout. Failure to establish the session boundary yields no candidates.
"""
import json
from pathlib import Path
import re
import sys
import time

import dbus
from gi.repository import GioUnix

SYSTEMD = "org.freedesktop.systemd1"
UNIT = SYSTEMD + ".Unit"
SERVICE = SYSTEMD + ".Service"
SECOND = 1_000_000  # systemd expresses CLOCK_MONOTONIC timestamps in microseconds.


def property_reader(bus, path):
    """Return a read-only proxy for one unit on the given session bus. D-Bus errors propagate."""
    return dbus.Interface(bus.get_object(SYSTEMD, path, introspect=False), dbus.PROPERTIES_IFACE)


def desktop(source):
    """Resolve an installed launcher path to its ID and optional class, or return None on ambiguity.

    Recheck XDG precedence, visibility and file type. Do not open arbitrary files supplied by a unit.
    """
    path = Path(source)
    if not path.is_absolute() or not re.fullmatch(r"[\w][\w.+-]{0,239}\.desktop", path.name, re.ASCII):
        return None
    try:
        info = GioUnix.DesktopAppInfo.new(path.name)
    except TypeError:
        # PyGObject raises for a null GDesktopAppInfo, including removed and hidden entries.
        return None
    if not info or info.get_filename() != str(path) or not path.is_file():
        return None
    if info.get_is_hidden() or info.get_nodisplay() or info.get_boolean("Terminal") or not info.should_show():
        return None
    return {"id": path.stem, "class": info.get_startup_wm_class() or ""}


def eligible(unit, service, start, now):
    """Check a transient unit against this login's monotonic time range. Return False on missing evidence."""
    launched = service.get("ExecMainStartTimestampMonotonic", 0)
    ended = service.get("ExecMainExitTimestampMonotonic", 0)
    return (unit.get("Transient") and unit.get("ActiveState") == "failed"
            and service.get("Result") == "exit-code" and service.get("ExecMainCode") == 1
            and 0 < service.get("ExecMainStatus", 0) < 256
            and 0 < start <= launched <= start + 8 * SECOND
            and launched <= ended <= now and ended - launched <= 6 * SECOND)


def probe(bus):
    """Read the current restore interval and failed GUI units. Return at most 32 candidates or fail closed.

    The single-threaded child has a second, independent timeout in the coordinator. Ignore units
    that disappeared before inspection. Never classify a previous session or a helper restart as login.
    """
    manager = dbus.Interface(bus.get_object(SYSTEMD, "/org/freedesktop/systemd1", introspect=False),
                             SYSTEMD + ".Manager")
    times = []
    for name in ("kworkspacerecall.service", "plasma-restoresession.service"):
        props = property_reader(bus, manager.GetUnit(name, timeout=1))
        times.append(int(props.Get(SERVICE, "ExecMainStartTimestampMonotonic", timeout=1)))
    helper, start = times
    now = time.monotonic_ns() // 1000
    if not 0 < helper <= start <= now or now - start > 25 * SECOND:
        return []
    launches = manager.ListUnitsByPatterns([], ["app-*.service"], signature="asas", timeout=1)
    recent = {}
    for name, _, _, state, _, _, path, *_ in launches:
        if not re.fullmatch(r"app-.+@[0-9a-f]{32}\.service", name):
            continue
        try:
            props = property_reader(bus, path)
            source = str(props.Get(UNIT, "SourcePath", timeout=1))
            if not source.endswith(".desktop"):
                continue
            timestamp = int(props.Get(SERVICE, "ExecMainStartTimestampMonotonic", timeout=1))
            if timestamp < start:
                continue
            # A newer successful, pending or still running attempt supersedes the failed one.
            if source in recent and recent[source][0] > timestamp:
                continue
            failed = state == "failed" and eligible(props.GetAll(UNIT, timeout=1),
                                                    props.GetAll(SERVICE, timeout=1), start, now)
            recent[source] = timestamp, failed
        except dbus.DBusException:
            continue
    found = []
    for source, (_, failed) in recent.items():
        if failed and (item := desktop(source)):
            found.append(item)
    return found if len(found) <= 32 else []


if __name__ == "__main__":
    try:
        print(json.dumps({"candidates": probe(dbus.SessionBus())}))
    except (dbus.DBusException, OSError, ValueError):
        sys.exit(1)
