"""Reject empty documentation in Doxygen's active index, including private functions and Qt slots."""
from pathlib import Path
from xml.etree import ElementTree

root = Path("builddir/docs/xml")
index = ElementTree.parse(root / "index.xml")
checked = set()
missing = set()
for entry in index.iter("compound"):
    # Work from the index rather than globbing old XML after a rename or removal.
    document = ElementTree.parse(root / (entry.attrib["refid"] + ".xml"))
    for member in document.iter("memberdef"):
        if member.get("kind") not in {"function", "signal", "slot"}:
            continue
        checked.add(member.attrib["id"])
        sections = (member.find("briefdescription"), member.find("detaileddescription"))
        if not any("".join(section.itertext()).strip() for section in sections if section is not None):
            missing.add(member.findtext("qualifiedname") or member.findtext("name"))
if not checked or missing:
    raise SystemExit(f"Documentation check failed. Empty index or undocumented members: {sorted(missing)}")
print(f"Documentation present for {len(checked)} indexed C++ functions, signals and slots.")
