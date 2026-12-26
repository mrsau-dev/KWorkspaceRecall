# Build, review and package

## Matching inputs

The verified toolchain used Kubuntu 26.04 x86-64, kwin-wayland and plasma-workspace 4:6.6.7-0ubuntu0.1, Qt 6.10.2, KDE Frameworks 6.24, GCC 15.2, CMake 4.2.3 and Doxygen 1.15. Private KWin interfaces can change between patch releases. The build checks the installed SDK version macro and the source tree version. The module embeds KWin's factory IID. The lab and stage scripts check the installed kwin-wayland package. A different version requires a fresh adapter review and rebuild.

Typical Ubuntu build packages include build-essential, cmake, doxygen, graphviz, kwin-dev, qt6-base-dev, qt6-base-dev-tools, qt6-declarative-dev, libqt6sql6-sqlite and libkf6kcmutils-dev. Use an external matching source tree for src/tiles and src/scripting. A configured Ubuntu source repository can supply the source with `apt-get source kwin=4:6.6.7-0ubuntu0.1` from a separate development directory. No administrator access is required for the build. When using extracted development headers, ensure the running system has the corresponding shared libraries and SQL driver.

From the repository root run

```bash
export SDK=/usr
scripts/build.sh -DKWIN_SOURCE=/path/to/kwin-6.6.7
ctest --test-dir builddir --output-on-failure
scripts/lint.sh
```

Replace the source path with the matching checkout. SDK points at the prefix containing include and lib. The CMake cache retains KWIN_SOURCE across subsequent builds. The build uses runtime SONAMEs and generates Qt meta-object files separately to support an extracted SDK without installing development packages into the running desktop.

The lint script requires clang-format-21, clang-tidy-21 and Clang's built-in headers. For extracted Clang tools, pass `--extra-arg=-resource-dir=/path/to/usr/lib/llvm-21/lib/clang/21`. The selected checks cover potential use after move, dangling handles, integer division, nullptr and unnecessary copies. Passing those checks is limited evidence.

## Documentation

The docs target runs Doxygen with private and static extraction and warnings as errors, then validates active XML entries using scripts/check-docs.py. Read builddir/docs/html/index.html locally. The checker covers indexed C++ functions, slots and signals. Python driver functions use docstrings. Bash launchers state their behavior at the top. Generated Qt code remains outside the repository.

## Debian binary package

Run `scripts/package-deb.sh` after a successful build. Install dpkg-dev, qt6-base-dev-tools and desktop-file-utils on the build host. The script checks Qt's reported plugin directory against the Debian multiarch triplet, runs CTest, stages under a temporary DESTDIR and uses dpkg-shlibdeps for the ELF dependencies. Additional runtime requirements and KWin ABI bounds live in `packaging/debian/control`. The archive has root-owned files and no maintainer scripts. Building requires no root access.

```bash
scripts/package-deb.sh
tests/package.sh
scripts/lab.sh 1
```

The package lifecycle test requires fakeroot. The lab needs bubblewrap with read-only overlay support. See [discovery](Discovery.md) for the package layout and [installation](UserTest.md) for account activation.

## Checkout-only rehearsal

```bash
scripts/install.sh
scripts/uninstall.sh
```

Installation stages the Qt helper, version-specific module, settings plugin, launcher and documentation under local/ inside the repository. Removal validates paths and deletes only files recorded in its manifest. An existing prefix is refused. Do not run either step with sudo.

The checkout stage is intentionally inactive. The [private lab](Testing.md) uses the actual package contents under a temporary read-only view of /usr. It supplies the explicit placement gate to both processes and can enable a second plugin in the disposable profile.

## Storage compatibility

This is the first persistent schema. The former feasibility test used temporary files and had no deployed database. Empty schema 0 initializes transactionally. Unknown schemas and nonempty unversioned databases are refused. Never change the version number to force a database open. A future migration must back up the source, test upgrade and restore on synthetic revisions, validate the converted records and retain a recovery path. There is no existing production schema migration in this build.

## Tagged installer

The public entry point is `main/install.sh`. It uses curl and Python 3 to read every page of the [public GitHub tags API](https://docs.github.com/en/rest/repos/repos#list-repository-tags). Stable means a tag named exactly `vMAJOR.MINOR.PATCH`, with three nonnegative decimal integers and no leading zeros. The installer compares them numerically. Use suffixes such as `-beta.1` or `-rc.1` for previews. Every published numeric tag is eligible immediately, regardless of any GitHub Release label.

If the API returns an HTTP error such as a rate limit, discard any partial results. The installer tries a fresh `git ls-remote` over HTTPS without cloning. An explicit `--version X.Y.Z` bypasses both lookups. Unknown arguments, malformed data, no complete response or no eligible tags stop the installer. Once selected, the tag supplies both the archive and its `upgrade.sh`. The embedded VERSION must agree with the tag. A failed download or mismatch stops before the driver runs. Untagged commits cannot change the selected application build.

The driver checks the active session and APT tools, obtains headers in a private directory, verifies the Ubuntu KWin source digest and tests the resulting package in a separate virtual desktop. The login probe requires python3-dbus, python3-gi and gir1.2-glib-2.0. The KDE launcher comes from kde-cli-tools. Use `./upgrade.sh --check` for the current checkout or `./install.sh --check` for the latest stable tag. Missing tools are reported without installing them.

Keep VERSION and Doxyfile in sync. Run the full repository tests and a clean archive rehearsal before tagging. Publish the tested commit with an annotated `vX.Y.Z` tag. Never reuse an existing tag. Keep the public command unchanged across releases and confirm the version reported by the online check afterward.
