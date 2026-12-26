#!/usr/bin/python3 -I
"""Read transient KDE launch evidence for this login. No launch, config changes or command-line replay.

The helper sends its permissions over stdin once per login. Only installed desktop IDs, public
window classes and launch reasons cross stdout. Missing session boundaries yield no candidates.
"""
import json
from pathlib import Path
import re
import sys
import time

import dbus
from gi.repository import Gio, GioUnix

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


def names(item):
    """Return comparable, nonempty launcher and window-class IDs from validated metadata. No I/O."""
    return {value.strip().casefold() for value in (item["id"], item["class"]) if value.strip()}


def missing_apps(approved, attempted):
    """Resolve explicit IDs against installed GUI entries. Skip absent, ambiguous or attempted apps.

    Read only XDG metadata in the isolated probe. Return one candidate per launcher even when two
    names alias it. The coordinator rechecks live windows, consent and exclusions before starting it.
    """
    if not approved:
        return []
    wanted = set(approved)
    matches = {app: {} for app in wanted}
    for info in Gio.AppInfo.get_all():
        if not isinstance(info, GioUnix.DesktopAppInfo) or not info.get_filename():
            continue
        entry = {"id": Path(info.get_filename()).stem, "class": info.get_startup_wm_class() or ""}
        if not wanted.intersection(names(entry)):
            continue
        item = desktop(info.get_filename())
        if item:
            for app in wanted.intersection(names(item)):
                matches[app][item["id"]] = item
    found = {}
    for candidates in matches.values():
        if len(candidates) == 1:
            item = next(iter(candidates.values()))
            if names(item).isdisjoint(attempted):
                found[item["id"]] = dict(item, kind="missing")
    return list(found.values())


def probe(bus, approved=(), retry=True):
    """Read login units for the supplied bus, missing-app IDs and independent retry permission.

    Return at most 32 candidates. A disappearing unit cancels missing-app detection. Other bus
    errors propagate. The coordinator separately bounds the child lifetime to four seconds.
    """
    manager = dbus.Interface(bus.get_object(SYSTEMD, "/org/freedesktop/systemd1", introspect=False),
                             SYSTEMD + ".Manager")
    times = []
    for name in ("kworkspacerecall.service", "plasma-restoresession.service"):
        props = property_reader(bus, manager.GetUnit(name, timeout=1))
        times.append(int(props.Get(SERVICE, "ExecMainStartTimestampMonotonic", timeout=1)))
    if approved and props.Get(UNIT, "ActiveState", timeout=1) not in ("inactive", "active"):
        approved = ()
    helper, start = times
    now = time.monotonic_ns() // 1000
    if not 0 < helper <= start <= now or now - start > 25 * SECOND:
        return []
    launches = manager.ListUnitsByPatterns([], ["app-*.service", "app-*.scope"], signature="asas", timeout=1)
    recent = {}
    attempted = set()
    for name, _, _, state, _, _, path, *_ in launches:
        transient = re.fullmatch(r"app-.+@[0-9a-f]{32}\.service", name)
        if not approved and not (retry and transient):
            continue
        # Active scopes may have no desktop SourcePath. Include their systemd-escaped app names.
        if approved:
            unit_id = re.sub(r"(@[a-f0-9]+|-[0-9]+)?\.(service|scope)$", "", str(name)[4:])
            unit_id = re.sub(r"\\x([0-9a-fA-F]{2})", lambda m: chr(int(m[1], 16)), unit_id)
            attempted.update((unit_id.casefold(), unit_id.partition("-")[2].casefold()))
        try:
            props = property_reader(bus, path)
            source = str(props.Get(UNIT, "SourcePath", timeout=1))
            if not source.endswith(".desktop"):
                continue
            if approved:
                attempted.add(Path(source).stem.casefold())
                if item := desktop(source):
                    attempted.update(names(item))
            if not retry or not transient:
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
            # A disappearing unit is not evidence that Plasma skipped an application.
            approved = ()
            continue
    found = missing_apps(approved, attempted)
    for source, (_, failed) in recent.items():
        if failed and (item := desktop(source)):
            found.append(dict(item, kind="failed"))
    return found if len(found) <= 32 else []


if __name__ == "__main__":
    try:
        request = json.load(sys.stdin)
        approved = request.get("approved", [])
        if not isinstance(approved, list) or len(approved) > 256 or not all(isinstance(a, str) for a in approved):
            sys.exit(1)
        print(json.dumps({"candidates": probe(dbus.SessionBus(), approved, request.get("retry") is True)}))
    except (dbus.DBusException, OSError, ValueError):
        sys.exit(1)
