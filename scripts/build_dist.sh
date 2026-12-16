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

echo "Assembling distributable bundle in $DIST_DIR..."
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR/bin" "$DIST_DIR/lib/std" "$DIST_DIR/docs/api" \
         "$DIST_DIR/examples" "$DIST_DIR/benchmarks" \
         "$DIST_DIR/tools/aksum_selfhost/src" "$DIST_DIR/tools/aksum_selfhost/tests" \
         "$DIST_DIR/studio"

cp "$ROOT_DIR/c-compiler/build/aksum" "$DIST_DIR/bin/aksum"
cp "$ROOT_DIR/c-compiler/build/libaksum_rt.a" "$DIST_DIR/bin/libaksum_rt.a"
chmod 755 "$DIST_DIR/bin/aksum"
if [ -f "$ROOT_DIR/LICENSE" ]; then
    cp "$ROOT_DIR/LICENSE" "$DIST_DIR/LICENSE"
fi
if [ -f "$ROOT_DIR/RELEASE_NOTES.md" ]; then
    cp "$ROOT_DIR/RELEASE_NOTES.md" "$DIST_DIR/RELEASE_NOTES.md"
fi

cp "$ROOT_DIR"/lib/std/*.ak "$DIST_DIR/lib/std/"
cp "$ROOT_DIR"/examples/*.ak "$DIST_DIR/examples/"
cp "$ROOT_DIR"/examples/*.ኣክ "$DIST_DIR/examples/" 2>/dev/null || true
if [ -d "$ROOT_DIR/examples/geez_native" ]; then
    cp -r "$ROOT_DIR/examples/geez_native" "$DIST_DIR/examples/"
    rm -rf "$DIST_DIR/examples/geez_native/target" "$DIST_DIR/examples/geez_native/.aksum"
fi
cp "$ROOT_DIR"/benchmarks/*.ak "$ROOT_DIR"/benchmarks/*.c "$ROOT_DIR"/benchmarks/*.sh "$DIST_DIR/benchmarks/" 2>/dev/null || true
cp "$ROOT_DIR"/tools/aksum_selfhost/aksum.toml "$DIST_DIR/tools/aksum_selfhost/" 2>/dev/null || true
cp "$ROOT_DIR"/tools/aksum_selfhost/src/*.ak "$DIST_DIR/tools/aksum_selfhost/src/" 2>/dev/null || true
cp "$ROOT_DIR"/tools/aksum_selfhost/tests/*.ak "$DIST_DIR/tools/aksum_selfhost/tests/" 2>/dev/null || true
cp "$ROOT_DIR/package.json" "$ROOT_DIR/server.ts" "$ROOT_DIR/.env.example" "$DIST_DIR/studio/" 2>/dev/null || true

for docfile in "$ROOT_DIR"/*.md "$ROOT_DIR"/docs/*.md; do
    if [ -f "$docfile" ]; then
        cp "$docfile" "$DIST_DIR/docs/"
    fi
done
cp "$ROOT_DIR"/docs/api/* "$DIST_DIR/docs/api/"

cat > "$DIST_DIR/install.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

PREFIX="/usr/local"
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --prefix=*)
            PREFIX="${1#*=}"
            shift
            ;;
        -h|--help)
            echo "Usage: ./install.sh [--prefix <dir>]"
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
done

SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$PREFIX/bin" "$PREFIX/lib/std" "$PREFIX/share/doc/aksum/api" "$PREFIX/share/aksum/examples"

cp "$SRC_DIR/bin/aksum" "$PREFIX/bin/aksum"
cp "$SRC_DIR/bin/libaksum_rt.a" "$PREFIX/lib/libaksum_rt.a"
chmod 755 "$PREFIX/bin/aksum"
cp "$SRC_DIR"/lib/std/*.ak "$PREFIX/lib/std/"
cp "$SRC_DIR"/examples/*.ak "$PREFIX/share/aksum/examples/"
cp "$SRC_DIR"/examples/*.ኣክ "$PREFIX/share/aksum/examples/" 2>/dev/null || true
if [ -d "$SRC_DIR/examples/geez_native" ]; then
    cp -r "$SRC_DIR/examples/geez_native" "$PREFIX/share/aksum/examples/"
fi
cp "$SRC_DIR"/docs/*.md "$PREFIX/share/doc/aksum/" 2>/dev/null || true
cp "$SRC_DIR"/docs/api/* "$PREFIX/share/doc/aksum/api/"
for meta in MANIFEST.json SBOM.spdx.json BUILD_METADATA.json SUPPORTED_TARGETS.json RELEASE_NOTES.md; do
    if [ -f "$SRC_DIR/$meta" ]; then
        cp "$SRC_DIR/$meta" "$PREFIX/share/doc/aksum/$meta"
    fi
done

echo "Installed AKSUM 3.0.1 Native to $PREFIX"
echo "  Binary : $PREFIX/bin/aksum"
echo "  Stdlib : $PREFIX/lib/std"
echo "  Docs   : $PREFIX/share/doc/aksum"
echo "Add to PATH if needed: export PATH=\"$PREFIX/bin:\$PATH\""
EOF
chmod 755 "$DIST_DIR/install.sh"

cat > "$DIST_DIR/uninstall.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

PREFIX="/usr/local"
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --prefix=*)
            PREFIX="${1#*=}"
            shift
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
done

rm -f "$PREFIX/bin/aksum" "$PREFIX/lib/libaksum_rt.a"
rm -rf "$PREFIX/lib/std" "$PREFIX/share/doc/aksum" "$PREFIX/share/aksum"
echo "Uninstalled AKSUM 3.0.1 Native from $PREFIX"
EOF
chmod 755 "$DIST_DIR/uninstall.sh"

# Generate MANIFEST.json, SBOM.spdx.json, BUILD_METADATA.json, SUPPORTED_TARGETS.json, and SHA256SUMS deterministically
(
    cd "$DIST_DIR"
    python3 - "$VERSION" "$SOURCE_DATE_EPOCH" <<'PY'
import datetime, glob, hashlib, json, os, platform, subprocess, sys

ver = sys.argv[1]
epoch = int(sys.argv[2])
created_iso = datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
stdlib_count = len(glob.glob("lib/std/*.ak"))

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
rt_sha = next((x["sha256"] for x in files if x["path"] == "bin/libaksum_rt.a"), "")

manifest = {
    "name": "aksum-native",
    "version": ver,
    "target": "x86_64-linux-gnu",
    "license": "MIT",
    "sourceDateEpoch": epoch,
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

supported_targets = {
    "version": ver,
    "targets": [
        {
            "triple": "x86_64-linux-gnu",
            "aliases": ["x86_64-linux"],
            "tier": "tier-1-verified",
            "compile": "native ELF64/ET_REL/ET_DYN",
            "link": "built-in independent ELF64 linker",
            "runtimeExecution": "verified on host Linux x86_64",
        },
        {
            "triple": "wasm32-wasi",
            "aliases": [],
            "tier": "tier-1-verified",
            "compile": "native WASI WebAssembly emitter",
            "runtimeExecution": "verified via Node WASI preview1",
        },
        {
            "triple": "wasm32",
            "aliases": [],
            "tier": "tier-1-module-verified",
            "compile": "zero-import standalone WebAssembly emitter",
            "runtimeExecution": "verified via WebAssembly.validate & host JS export calls",
        },
        {
            "triple": "aarch64-linux-gnu",
            "aliases": ["aarch64-linux"],
            "tier": "cross-emit-only",
            "compile": "ELF64 ET_EXEC/ET_REL codegen verified via readelf",
            "runtimeExecution": "unverified (qemu-aarch64 / native ARM64 host unavailable)",
        },
        {
            "triple": "llvm-ir-backend",
            "aliases": ["--backend llvm"],
            "tier": "ir-emit-only",
            "compile": "LLVM IR (.ll) text emission verified",
            "runtimeExecution": "unverified (clang / llc / lli unavailable)",
        },
    ],
}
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
            "description": f"{stdlib_count} AKSUM standard library modules (lib/std/*.ak)",
        },
        {
            "name": "aksum-selfhost-frontend",
            "SPDXID": "SPDXRef-Package-Selfhost",
            "versionInfo": ver,
            "downloadLocation": "NOASSERTION",
            "licenseConcluded": "MIT",
            "licenseDeclared": "MIT",
            "filesAnalyzed": True,
            "description": "Self-hosted AKSUM compiler stages (tools/aksum_selfhost)",
        },
    ],
    "relationships": [
        {"spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES", "relatedSpdxElement": "SPDXRef-Package-Compiler"},
        {"spdxElementId": "SPDXRef-Package-Compiler", "relationshipType": "DEPENDS_ON", "relatedSpdxElement": "SPDXRef-Package-Stdlib"},
        {"spdxElementId": "SPDXRef-Package-Compiler", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-Package-Selfhost"},
    ],
}
with open("SBOM.spdx.json", "w", encoding="utf-8") as sf:
    json.dump(spdx, sf, indent=2)
    sf.write("\n")
PY
    find bin lib docs examples benchmarks tools studio install.sh uninstall.sh LICENSE RELEASE_NOTES.md MANIFEST.json BUILD_METADATA.json SUPPORTED_TARGETS.json SBOM.spdx.json -type f 2>/dev/null | sort | xargs sha256sum > SHA256SUMS
)

tar --sort=name --mtime="@${SOURCE_DATE_EPOCH}" --owner=0 --group=0 --numeric-owner -C "$ROOT_DIR/dist" -cf - AKSUM | gzip -n > "$TAR_PATH"
(cd "$ROOT_DIR/dist" && sha256sum "$TAR_NAME" > "${TAR_NAME}.sha256")

# Offline clean-machine install & uninstall verification
VERIFY_TMP="$(mktemp -d "${TMPDIR:-/tmp}/ak_dist_verify_XXXXXX")"
trap 'rm -rf "$VERIFY_TMP"' EXIT
tar -C "$VERIFY_TMP" -xzf "$TAR_PATH"
(cd "$VERIFY_TMP/AKSUM" && sha256sum -c SHA256SUMS >/dev/null)
mkdir -p "$VERIFY_TMP/prefix"
env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP" TMPDIR="$VERIFY_TMP" bash "$VERIFY_TMP/AKSUM/install.sh" --prefix "$VERIFY_TMP/prefix"
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" version | grep -q "3.0.1"
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" build "$VERIFY_TMP/prefix/share/aksum/examples/hello_geez.ak" -o "$VERIFY_TMP/hello_out"
"$VERIFY_TMP/hello_out" >/dev/null
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP" TMPDIR="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" build --target wasm32-wasi "$VERIFY_TMP/prefix/share/aksum/examples/hello_geez.ak" -o "$VERIFY_TMP/hello.wasm"
env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP" bash "$VERIFY_TMP/AKSUM/uninstall.sh" --prefix "$VERIFY_TMP/prefix"
test ! -e "$VERIFY_TMP/prefix/bin/aksum"
test ! -e "$VERIFY_TMP/prefix/lib/libaksum_rt.a"
test ! -e "$VERIFY_TMP/prefix/lib/std"

echo "Distributable bundle ready & offline install/uninstall verified:"
echo "  Directory : $DIST_DIR"
echo "  Tarball   : $TAR_PATH"
echo "  TarSHA256 : $(awk '{print $1}' "${TAR_PATH}.sha256")"
echo "  Manifest  : $DIST_DIR/MANIFEST.json"
echo "  Metadata  : $DIST_DIR/BUILD_METADATA.json"
echo "  Targets   : $DIST_DIR/SUPPORTED_TARGETS.json"
echo "  SBOM      : $DIST_DIR/SBOM.spdx.json"
