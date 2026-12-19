#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="3.0.1"
SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1797033600}"
DIST_DIR="$ROOT_DIR/dist/AKSUM"
TAR_NAME="aksum-${VERSION}-linux-x86_64.tar.gz"
TAR_PATH="$ROOT_DIR/dist/${TAR_NAME}"

echo "Building AKSUM ${VERSION} Native compiler..."
make -C "$ROOT_DIR/c-compiler" clean >/dev/null
make -C "$ROOT_DIR/c-compiler" all

echo "Generating offline API documentation (24 stdlib modules)..."
"$ROOT_DIR/c-compiler/build/aksum" doc "$ROOT_DIR/lib/std" -o "$ROOT_DIR/docs/api"

echo "Assembling universal distributable layout in $DIST_DIR..."
rm -rf "$DIST_DIR"
mkdir -p \
    "$DIST_DIR/bin" \
    "$DIST_DIR/lib/std" \
    "$DIST_DIR/std" \
    "$DIST_DIR/runtime" \
    "$DIST_DIR/templates" \
    "$DIST_DIR/examples" \
    "$DIST_DIR/docs/api" \
    "$DIST_DIR/fonts" \
    "$DIST_DIR/config"

cp "$ROOT_DIR/c-compiler/build/aksum" "$DIST_DIR/bin/aksum"
chmod 0755 "$DIST_DIR/bin/aksum"
cp "$ROOT_DIR/c-compiler/build/libaksum_rt.a" "$DIST_DIR/lib/libaksum_rt.a"
chmod 0644 "$DIST_DIR/lib/libaksum_rt.a"

cp "$ROOT_DIR/VERSION" "$DIST_DIR/VERSION"
if [ -f "$ROOT_DIR/LICENSE" ]; then
    cp "$ROOT_DIR/LICENSE" "$DIST_DIR/LICENSE"
fi
if [ -f "$ROOT_DIR/RELEASE_NOTES.md" ]; then
    cp "$ROOT_DIR/RELEASE_NOTES.md" "$DIST_DIR/RELEASE_NOTES.md"
fi

# Standard library (top-level std/ + lib/std/ compatibility)
cp "$ROOT_DIR"/lib/std/*.ak "$DIST_DIR/std/"
cp "$ROOT_DIR"/lib/std/*.ak "$DIST_DIR/lib/std/"
chmod 0644 "$DIST_DIR"/std/*.ak "$DIST_DIR"/lib/std/*.ak

# Runtime source and headers (no dev/test clutter)
cp "$ROOT_DIR/c-compiler/runtime/runtime.c" "$DIST_DIR/runtime/runtime.c"
cp "$ROOT_DIR/c-compiler/include/runtime.h" "$DIST_DIR/runtime/runtime.h"

# Project templates
if [ -d "$ROOT_DIR/templates" ]; then
    cp -r "$ROOT_DIR/templates/." "$DIST_DIR/templates/"
    rm -rf "$DIST_DIR"/templates/*/target "$DIST_DIR"/templates/*/.aksum
fi

# End-user examples
cp "$ROOT_DIR"/examples/*.ak "$DIST_DIR/examples/"
cp "$ROOT_DIR"/examples/*.ኣክ "$DIST_DIR/examples/" 2>/dev/null || true
if [ -d "$ROOT_DIR/examples/geez_native" ]; then
    cp -r "$ROOT_DIR/examples/geez_native" "$DIST_DIR/examples/"
    rm -rf "$DIST_DIR/examples/geez_native/target" "$DIST_DIR/examples/geez_native/.aksum"
fi

# User documentation & offline API docs
for docfile in "$ROOT_DIR/docs"/*.md; do
    if [ -f "$docfile" ]; then
        cp "$docfile" "$DIST_DIR/docs/"
    fi
done
for topdoc in "$ROOT_DIR/README.md" "$ROOT_DIR/RELEASE_NOTES.md" "$ROOT_DIR/SECURITY.md"; do
    if [ -f "$topdoc" ]; then
        cp "$topdoc" "$DIST_DIR/docs/"
    fi
done
cp "$ROOT_DIR"/docs/api/* "$DIST_DIR/docs/api/"

# Configuration & target metadata
cp "$ROOT_DIR/config/aksum.conf" "$DIST_DIR/config/aksum.conf"
cp "$ROOT_DIR/config/targets.json" "$DIST_DIR/config/targets.json"
cp "$ROOT_DIR/packaging/linux/aksum.xml" "$DIST_DIR/config/aksum.xml"

# Ge'ez Ethiopic fonts (OFL-1.1 when present on host) & font check script
cp "$ROOT_DIR/fonts/ETHIOPIC_FONTS.md" "$DIST_DIR/fonts/"
cp "$ROOT_DIR/fonts/check_fonts.sh" "$DIST_DIR/fonts/"
chmod 0755 "$DIST_DIR/fonts/check_fonts.sh"
if [ -f /usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf ]; then
    cp /usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf "$DIST_DIR/fonts/"
fi
if [ -f /usr/share/fonts/truetype/noto/NotoSansEthiopic-Bold.ttf ]; then
    cp /usr/share/fonts/truetype/noto/NotoSansEthiopic-Bold.ttf "$DIST_DIR/fonts/"
fi
if [ -f /usr/share/doc/fonts-noto-core/copyright ]; then
    cp /usr/share/doc/fonts-noto-core/copyright "$DIST_DIR/fonts/NotoSansEthiopic-LICENSE.txt"
fi

# Universal POSIX install/uninstall scripts
cp "$ROOT_DIR/packaging/linux/install.sh" "$DIST_DIR/install.sh"
cp "$ROOT_DIR/packaging/linux/uninstall.sh" "$DIST_DIR/uninstall.sh"
chmod 0755 "$DIST_DIR/install.sh" "$DIST_DIR/uninstall.sh"

# Generate MANIFEST.json, SBOM.spdx.json, BUILD_METADATA.json, SUPPORTED_TARGETS.json, and SHA256SUMS deterministically
(
    cd "$DIST_DIR"
    python3 - "$VERSION" "$SOURCE_DATE_EPOCH" <<'PY'
import datetime, glob, hashlib, json, os, platform, subprocess, sys

ver = sys.argv[1]
epoch = int(sys.argv[2])
created_iso = datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
stdlib_count = len(glob.glob("std/*.ak"))

files = []
for root, _, names in os.walk("."):
    for nm in names:
        rel = os.path.normpath(os.path.join(root, nm))
        if rel in ("MANIFEST.json", "SBOM.spdx.json", "BUILD_METADATA.json", "SUPPORTED_TARGETS.json", "SHA256SUMS"):
            continue
        with open(rel, "rb") as f:
            data = f.read()
        files.append({
            "path": rel,
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        })
files.sort(key=lambda x: x["path"])

aksum_sha = next((x["sha256"] for x in files if x["path"] == "bin/aksum"), "")
rt_sha = next((x["sha256"] for x in files if x["path"] == "lib/libaksum_rt.a"), "")

manifest = {
    "name": "aksum-native",
    "version": ver,
    "target": "x86_64-linux-gnu",
    "license": "MIT",
    "sourceDateEpoch": epoch,
    "layout": ["bin", "lib", "std", "runtime", "templates", "examples", "docs", "fonts", "config"],
    "compiler": {"binary": "bin/aksum", "arch": "x86_64-linux", "sha256": aksum_sha},
    "stdlibModules": stdlib_count,
    "fileCount": len(files),
    "files": files,
}
with open("MANIFEST.json", "w", encoding="utf-8") as mf:
    json.dump(manifest, mf, indent=2)
    mf.write("\n")

gcc_ver = subprocess.check_output(["gcc", "--version"], text=True).splitlines()[0].strip()
build_meta = {
    "version": ver,
    "sourceDateEpoch": epoch,
    "createdUtc": created_iso,
    "hostArch": platform.machine(),
    "hostOs": platform.system().lower(),
    "cCompiler": gcc_ver,
    "compilerBinarySha256": aksum_sha,
    "runtimeArchiveSha256": rt_sha,
    "stdlibModuleCount": stdlib_count,
    "reproducibleFlags": ["-ffile-prefix-map", "ar rcsD", "tar --sort=name --numeric-owner", "gzip -n"],
}
with open("BUILD_METADATA.json", "w", encoding="utf-8") as bf:
    json.dump(build_meta, bf, indent=2)
    bf.write("\n")

with open("config/targets.json", "r", encoding="utf-8") as ct:
    supported_targets = json.load(ct)
with open("SUPPORTED_TARGETS.json", "w", encoding="utf-8") as tf:
    json.dump(supported_targets, tf, indent=2)
    tf.write("\n")

spdx = {
    "spdxVersion": "SPDX-2.3",
    "dataLicense": "CC0-1.0",
    "SPDXID": "SPDXRef-DOCUMENT",
    "name": f"AKSUM-Native-{ver}",
    "documentNamespace": f"https://aksum-lang.org/spdx/aksum-{ver}-x86_64-linux",
    "creationInfo": {
        "created": created_iso,
        "creators": [f"Tool: aksum-build-dist-{ver}"],
    },
    "packages": [
        {
            "name": "aksum-compiler",
            "SPDXID": "SPDXRef-Package-Compiler",
            "versionInfo": ver,
            "downloadLocation": "NOASSERTION",
            "licenseConcluded": "MIT",
            "licenseDeclared": "MIT",
            "filesAnalyzed": True,
            "description": "Standalone C11 AKSUM compiler, x86-64 ELF64 assembler/linker, WASM emitter, debugger, profiler, LSP, and pkg manager",
        },
        {
            "name": "aksum-stdlib",
            "SPDXID": "SPDXRef-Package-Stdlib",
            "versionInfo": ver,
            "downloadLocation": "NOASSERTION",
            "licenseConcluded": "MIT",
            "licenseDeclared": "MIT",
            "filesAnalyzed": True,
            "description": f"{stdlib_count} AKSUM standard library modules (std/*.ak)",
        },
    ],
    "relationships": [
        {"spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES", "relatedSpdxElement": "SPDXRef-Package-Compiler"},
        {"spdxElementId": "SPDXRef-Package-Compiler", "relationshipType": "DEPENDS_ON", "relatedSpdxElement": "SPDXRef-Package-Stdlib"},
    ],
}
if os.path.isfile("fonts/NotoSansEthiopic-Regular.ttf"):
    spdx["packages"].append({
        "name": "noto-sans-ethiopic",
        "SPDXID": "SPDXRef-Package-Fonts",
        "versionInfo": "2.x",
        "downloadLocation": "NOASSERTION",
        "licenseConcluded": "OFL-1.1",
        "licenseDeclared": "OFL-1.1",
        "filesAnalyzed": True,
        "description": "Bundled Noto Sans Ethiopic TrueType font for Ge'ez rendering",
    })
    spdx["relationships"].append({
        "spdxElementId": "SPDXRef-Package-Compiler",
        "relationshipType": "OPTIONAL_DEPENDENCY_OF",
        "relatedSpdxElement": "SPDXRef-Package-Fonts",
    })

with open("SBOM.spdx.json", "w", encoding="utf-8") as sf:
    json.dump(spdx, sf, indent=2)
    sf.write("\n")
PY
    find bin lib std runtime templates examples docs fonts config install.sh uninstall.sh VERSION LICENSE RELEASE_NOTES.md MANIFEST.json BUILD_METADATA.json SUPPORTED_TARGETS.json SBOM.spdx.json -type f 2>/dev/null | sort | xargs sha256sum > SHA256SUMS
)

tar --sort=name --mtime="@${SOURCE_DATE_EPOCH}" --owner=0 --group=0 --numeric-owner -C "$ROOT_DIR/dist" -cf - AKSUM | gzip -n > "$TAR_PATH"
(cd "$ROOT_DIR/dist" && sha256sum "$TAR_NAME" > "${TAR_NAME}.sha256")

# Offline clean-machine install, upgrade, usage, and uninstall verification
VERIFY_TMP="$(mktemp -d "${TMPDIR:-/tmp}/ak_dist_verify_XXXXXX")"
trap 'rm -rf "$VERIFY_TMP"' EXIT
tar -C "$VERIFY_TMP" -xzf "$TAR_PATH"
(cd "$VERIFY_TMP/AKSUM" && sha256sum -c SHA256SUMS >/dev/null)
mkdir -p "$VERIFY_TMP/prefix" "$VERIFY_TMP/home/.aksum"
echo "# user config preserved" > "$VERIFY_TMP/home/.aksum/config.toml"

env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" bash "$VERIFY_TMP/AKSUM/install.sh" --prefix "$VERIFY_TMP/prefix" --quiet
# Re-install (upgrade simulation) and verify user config preserved
env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" bash "$VERIFY_TMP/AKSUM/install.sh" --prefix "$VERIFY_TMP/prefix" --quiet
grep -q "user config preserved" "$VERIFY_TMP/home/.aksum/config.toml"

env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" version | grep -q "3.0.1"
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" doctor --json | grep -q '"status": "READY"'
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" build "$VERIFY_TMP/prefix/examples/hello_geez.ak" -o "$VERIFY_TMP/hello_out"
"$VERIFY_TMP/hello_out" >/dev/null
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" build --target wasm32-wasi "$VERIFY_TMP/prefix/examples/hello_geez.ak" -o "$VERIFY_TMP/hello.wasm"

(
    cd "$VERIFY_TMP"
    env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" new hello >/dev/null
    cd hello
    env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" run >/dev/null
    env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP/home" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" test >/dev/null
)

env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP/home" bash "$VERIFY_TMP/AKSUM/uninstall.sh" --prefix "$VERIFY_TMP/prefix" --yes
test ! -e "$VERIFY_TMP/prefix/bin/aksum"
test ! -e "$VERIFY_TMP/prefix/lib/libaksum_rt.a"
test ! -e "$VERIFY_TMP/prefix/std"
test ! -e "$VERIFY_TMP/prefix/lib/std"

echo "Distributable bundle ready & offline install/upgrade/uninstall verified:"
echo "  Directory : $DIST_DIR"
echo "  Tarball   : $TAR_PATH"
echo "  TarSHA256 : $(awk '{print $1}' "${TAR_PATH}.sha256")"
echo "  Manifest  : $DIST_DIR/MANIFEST.json"
echo "  Metadata  : $DIST_DIR/BUILD_METADATA.json"
echo "  Targets   : $DIST_DIR/SUPPORTED_TARGETS.json"
echo "  SBOM      : $DIST_DIR/SBOM.spdx.json"
