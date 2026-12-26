"""Run the piped installer with a fake GitHub server and an inert release in a disposable home."""
import io
import json
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest

INSTALLER = Path(__file__).resolve().parents[1] / "install.sh"
TAGS = "https://api.github.com/repos/mrsau-dev/KWorkspaceRecall/tags?per_page=100&page="
ARCHIVE = "https://codeload.github.com/mrsau-dev/KWorkspaceRecall/tar.gz/refs/tags/v"


class InstallerTest(unittest.TestCase):
    """Exercise the real Bash entry point without contacting GitHub, APT, KWin or a session bus."""

    def setUp(self):
        """Make a private curl replacement. Unexpected requests fail and all test files are temporary."""
        temporary = tempfile.TemporaryDirectory(prefix="installer test ")
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name)
        self.calls = self.home / "calls"
        self.calls.touch()
        curl = self.home / "curl"
        curl.write_text("""#!/bin/bash
set -eu
for url in "$@"; do
    [[ $url == https://* ]] || continue
    echo "$url" >> "$HOME/calls"
    [[ ! -e "$HOME/http-error" || $url != *"/tags?"*"page=$(cat "$HOME/http-error")" ]] || exit 22
    case "$url" in
        *'/tags?'*) cat "$HOME/page-${url##*=}"; exit ;;
        */refs/tags/v*) cp "$HOME/source.tar.gz" "${!#}"; exit ;;
    esac
done
exit 22
""")
        curl.chmod(0o700)
        git = self.home / "git"
        git.write_text("""#!/bin/bash
set -eu
[[ $GIT_TERMINAL_PROMPT == 0 && $* == '-c credential.helper= ls-remote --refs --tags https://github.com/mrsau-dev/KWorkspaceRecall.git refs/tags/v*' ]] || exit 2
echo git >> "$HOME/calls"
cat "$HOME/refs"
""")
        git.chmod(0o700)

    def page(self, *names, number=1):
        """Create a GitHub tag page from the given names. Propagate JSON or write errors."""
        (self.home / f"page-{number}").write_text(json.dumps([{"name": name} for name in names]))

    def archive(self, version, recorded=None):
        """Write an inert release with the requested root and VERSION. Raise on packaging failure."""
        driver = b'printf "%s\\n" "driver $#" "$@" >> "$HOME/driver"\n'
        with tarfile.open(self.home / "source.tar.gz", "w:gz") as tar:
            for name, data in (("VERSION", (recorded or version).encode()), ("upgrade.sh", driver)):
                member = tarfile.TarInfo(f"KWorkspaceRecall-{version}/{name}")
                member.size = len(data)
                tar.addfile(member, io.BytesIO(data))

    def invoke(self, *args, success=True):
        """Feed Bash the public script and arguments. Check exit status, cleanup and driver isolation."""
        result = subprocess.run(["bash", "-s", "--", *args], input=INSTALLER.read_bytes(), timeout=8,
                                capture_output=True, cwd=self.home,
                                env=dict(HOME=str(self.home), PATH=f"{self.home}:/usr/bin",
                                         XDG_SESSION_TYPE="wayland", XDG_CURRENT_DESKTOP="KDE"))
        self.assertEqual(result.returncode == 0, success, result.stderr)
        self.assertFalse(list(self.home.glob(".cache/kworkspacerecall/release.*")))
        driver = self.home / "driver"
        if success:
            expected = ["driver 1", "--check"] if "--check" in args else ["driver 0"]
            self.assertEqual(driver.read_text().splitlines(), expected)
        else:
            self.assertFalse(driver.exists())

    def test_default(self):
        """Omitting a version selects the highest numeric stable tag, regardless of ordering."""
        self.page("v0.9.8", "v1.0.0-rc.1", "v0.10.2", "v0.10.1", "v2.0.0+test", "main", "v03.0.0")
        self.archive("0.10.2")
        self.invoke()
        self.assertEqual(self.calls.read_text().splitlines(), [TAGS + "1", ARCHIVE + "0.10.2"])

    def test_pagination(self):
        """A later page can win. Forward only the requested check flag to the selected driver."""
        self.page(*[f"v0.0.{i}" for i in range(100)])
        self.page("v2.0.0", "v3.0.0-beta", number=2)
        self.archive("2.0.0")
        self.invoke("--check")
        self.assertEqual(self.calls.read_text().splitlines(), [TAGS + "1", TAGS + "2", ARCHIVE + "2.0.0"])

    def test_rate_limit(self):
        """Discard incomplete API results on HTTP failure and choose a stable tag from Git alone."""
        self.page(*[f"v9.0.{i}" for i in range(100)])
        (self.home / "http-error").write_text("2")
        (self.home / "refs").write_text("abc\trefs/tags/v0.0.1\ndef\trefs/tags/v0.0.2-beta\n")
        self.archive("0.0.1")
        self.invoke("--check")
        self.assertEqual(self.calls.read_text().splitlines(), [TAGS+"1", TAGS+"2", "git", ARCHIVE+"0.0.1"])

    def test_both_lookups_failed(self):
        """Unavailable or malformed Git output after an HTTP error must not run a driver."""
        (self.home / "http-error").write_text("1")
        self.invoke(success=False)
        (self.home / "refs").write_text("bad data")
        self.invoke(success=False)
        self.assertNotIn(ARCHIVE, self.calls.read_text())

    def test_pin(self):
        """An exact version with or without v skips discovery, even with check mode first."""
        self.archive("0.0.0")
        self.invoke("--check", "--version", "v0.0.0")
        (self.home / "driver").unlink()
        self.invoke("--version", "0.0.0")
        self.assertEqual(self.calls.read_text().splitlines(), [ARCHIVE + "0.0.0"] * 2)

    def test_invalid_options(self):
        """Reject missing, repeated, malformed and preview versions before making any request."""
        for args in (("--version",), ("--version", ""), ("--version", "../main"),
                     ("--version", "1.2.3-rc.1"), ("--version", "1.2.3\n"),
                     ("--version", "v1.0.0", "--version", "2.0.0"), ("--check", "--check"), ("--dev",)):
            with self.subTest(args=args):
                self.invoke(*args, success=False)
        self.assertEqual(self.calls.read_text(), "")

    def test_unavailable(self):
        """An unreadable page, invalid JSON or absence of stable tags cannot select a fallback."""
        self.page("v0.1.0-rc.1", "latest")
        self.invoke(success=False)
        (self.home / "page-1").write_text("invalid")
        self.invoke(success=False)
        self.page(*[f"v0.0.{i}" for i in range(100)])
        self.invoke(success=False)  # Page two is absent.
        self.assertNotIn(ARCHIVE, self.calls.read_text())

    def test_bad_archive(self):
        """Failed downloads and a mismatched embedded version must never start the driver."""
        self.page("v1.2.3")
        self.invoke(success=False)
        self.archive("1.2.3", recorded="1.2.4")
        self.invoke(success=False)


if __name__ == "__main__":
    unittest.main()
