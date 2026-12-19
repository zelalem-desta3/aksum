#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DIST="$ROOT/dist/AKSUM"
TAR="$ROOT/dist/aksum-3.0.1-linux-x86_64.tar.gz"
DEB="$ROOT/dist/aksum_3.0.1-1_amd64.deb"

echo "=== AKSUM Universal Distribution & Packaging E2E Test ==="

# 1. Build universal tarball & Debian .deb cleanly
bash "$ROOT/scripts/build_dist.sh"
bash "$ROOT/packaging/linux/build_deb.sh"

# 2. Verify universal layout & absence of internal dev/studio/benchmark files
for dir in bin lib std runtime templates examples docs fonts config; do
    test -d "$DIST/$dir" || { echo "Missing universal dir: $DIST/$dir" >&2; exit 1; }
done
for devdir in benchmarks tools studio; do
    test ! -e "$DIST/$devdir" || { echo "Unexpected dev dir in end-user bundle: $DIST/$devdir" >&2; exit 1; }
done
test -f "$DIST/VERSION"
test -f "$DIST/config/aksum.conf"
test -f "$DIST/config/targets.json"
test -f "$DIST/fonts/check_fonts.sh"
test -d "$DIST/templates/cli"
test -f "$DIST/templates/cli/src/main.ኣክ"

# Verify all 9 documentation guides exist
for doc in GETTING_STARTED.md WINDOWS_INSTALLATION.md LINUX_INSTALLATION.md MACOS_INSTALLATION.md \
           FIRST_AKSUM_PROGRAM.md BUILDING_AND_RUNNING.md TROUBLESHOOTING.md UNINSTALLING.md \
           APPLICATION_DISTRIBUTION.md INSTALLATION.md; do
    test -f "$ROOT/docs/$doc" || { echo "Missing doc: docs/$doc" >&2; exit 1; }
    test -f "$DIST/docs/$doc" || { echo "Missing dist doc: dist/AKSUM/docs/$doc" >&2; exit 1; }
done

# 3. Verify clean-machine install, upgrade, CLI doctor/setup/new/run/test/package/install/uninstall
TMP="$(mktemp -d "${TMPDIR:-/tmp}/aksum_dist_e2e_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$TMP/home" "$TMP/prefix"
tar -C "$TMP" -xzf "$TAR"
(cd "$TMP/AKSUM" && sha256sum -c SHA256SUMS >/dev/null)

env -i PATH="/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
    bash "$TMP/AKSUM/install.sh" --prefix "$TMP/prefix" --add-path --quiet

grep -q "$TMP/prefix/bin" "$TMP/home/.profile"

AK="$TMP/prefix/bin/aksum"
env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
    "$AK" --version | grep -q "3.0.1"
env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
    "$AK" setup --quiet
test -f "$TMP/home/.aksum/config.toml"

# Simulate user edit preserved on upgrade
echo "# custom-user-setting = 1" >> "$TMP/home/.aksum/config.toml"
env -i PATH="/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
    bash "$TMP/AKSUM/install.sh" --prefix "$TMP/prefix" --quiet
grep -q "custom-user-setting = 1" "$TMP/home/.aksum/config.toml"

# Doctor JSON schema verification
DOC_OUT="$(env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" "$AK" doctor --json)"
echo "$DOC_OUT" | grep -q '"status": "READY"'
echo "$DOC_OUT" | grep -q '"moduleCount": 24'

# Clean project creation -> build -> run -> test -> bundle -> install -> verify -> uninstall
(
    cd "$TMP"
    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" "$AK" new hello >/dev/null
    cd hello
    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" "$AK" run | grep -q "ሰላም AKSUM!"
    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" "$AK" test >/dev/null
    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" "$AK" package --app >/dev/null

    BUNDLE="target/hello-0.1.0-x86_64-linux-gnu.akbundle"
    test -f "$BUNDLE"
    test -f "${BUNDLE}.sha256"
    (cd target && sha256sum -c hello-0.1.0-x86_64-linux-gnu.akbundle.sha256 >/dev/null)

    # Install bundle into separate app prefix and run standalone executable
    mkdir -p "$TMP/app_pfx"
    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
        "$AK" install --bundle "$BUNDLE" --prefix "$TMP/app_pfx" >/dev/null
    "$TMP/app_pfx/bin/hello" | grep -q "ሰላም AKSUM!"

    # Tampered SHA-256 must fail
    if env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
        "$AK" install --bundle "$BUNDLE" --prefix "$TMP/app_pfx" \
        --sha256 "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff" 2>/dev/null; then
        echo "ERROR: tampered checksum should fail" >&2
        exit 1
    fi

    # Publish & uninstall app cleanly
    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
        "$AK" publish --bundle "$BUNDLE" --repo "$TMP/repo" >/dev/null
    test -f "$TMP/repo/hello-0.1.0-x86_64-linux-gnu.akbundle.sha256"

    env -i PATH="$TMP/prefix/bin:/usr/bin:/bin" HOME="$TMP/home" TMPDIR="$TMP" \
        "$AK" uninstall --app hello --prefix "$TMP/app_pfx" --yes >/dev/null
    test ! -e "$TMP/app_pfx/bin/hello"
)

# Clean uninstall of toolchain + purge
env -i PATH="/usr/bin:/bin" HOME="$TMP/home" \
    bash "$TMP/AKSUM/uninstall.sh" --prefix "$TMP/prefix" --purge --yes
test ! -e "$TMP/prefix/bin/aksum"
test ! -d "$TMP/prefix/std"
test ! -d "$TMP/home/.aksum"

# 4. Verify Debian .deb metadata, FHS paths, and extracted binary execution
(cd "$ROOT/dist" && sha256sum -c aksum_3.0.1-1_amd64.deb.sha256 >/dev/null)
DEB_LIST="$(dpkg-deb -c "$DEB")"
echo "$DEB_LIST" | grep -q "\./usr/bin/aksum"
echo "$DEB_LIST" | grep -q "\./usr/lib/aksum/std/io\.ak"
echo "$DEB_LIST" | grep -q "\./usr/share/mime/packages/aksum\.xml"

mkdir -p "$TMP/deb_ext"
dpkg-deb -x "$DEB" "$TMP/deb_ext"
"$TMP/deb_ext/usr/bin/aksum" --version | grep -q "3.0.1"
"$TMP/deb_ext/usr/bin/aksum" build --std-dir "$TMP/deb_ext/usr/lib/aksum/std" \
    "$TMP/deb_ext/usr/lib/aksum/examples/hello_geez.ak" -o "$TMP/deb_hello"
"$TMP/deb_hello" | grep -q "AKSUM"

# 5. Syntax/structure verification of Windows & macOS installer assets
grep -q "OutputBaseFilename=AKSUM-Setup-x64" "$ROOT/packaging/windows/aksum.iss"
grep -q '"\.ኣክ"' "$ROOT/packaging/windows/aksum.iss" || grep -q '\.ኣክ' "$ROOT/packaging/windows/aksum.iss"
bash -n "$ROOT/packaging/macos/build_macos_pkg.sh"
bash -n "$ROOT/packaging/macos/uninstall_macos.sh"
bash -n "$ROOT/packaging/linux/install.sh"
bash -n "$ROOT/packaging/linux/uninstall.sh"
bash -n "$ROOT/packaging/linux/build_rpm.sh"

echo "PASS: AKSUM Universal Distribution & Packaging E2E Verification"
