param(
    [string]$Version = "3.0.1",
    [string]$CompilerExe = "",
    [string]$ExtraDllsDir = ""
)

$ErrorActionPreference = "Stop"
$RootDir = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$StageDir = Join-Path $RootDir "dist\AKSUM-win-stage"

if (Test-Path $StageDir) {
    Remove-Item -Recurse -Force $StageDir
}

$Dirs = @("bin", "lib\std", "std", "runtime", "templates", "examples", "docs\api", "fonts", "config")
foreach ($d in $Dirs) {
    New-Item -ItemType Directory -Force -Path (Join-Path $StageDir $d) | Out-Null
}

# Locate compiler binary (static MinGW-w64 builds require no MSYS2 DLLs)
if ([string]::IsNullOrWhiteSpace($CompilerExe)) {
    $candidates = @(
        (Join-Path $RootDir "dist\windows-x64\aksum.exe"),
        (Join-Path $RootDir "c-compiler\build-win64\aksum.exe"),
        (Join-Path $RootDir "c-compiler\build\aksum.exe"),
        (Join-Path $RootDir "dist\AKSUM\bin\aksum.exe")
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { $CompilerExe = $c; break }
    }
}

if ([string]::IsNullOrWhiteSpace($CompilerExe) -or !(Test-Path $CompilerExe)) {
    throw "Could not find Windows aksum.exe binary. Build with 'make -C c-compiler windows' or pass -CompilerExe <path>."
}

Copy-Item $CompilerExe (Join-Path $StageDir "bin\aksum.exe") -Force

if (-not [string]::IsNullOrWhiteSpace($ExtraDllsDir) -and (Test-Path $ExtraDllsDir)) {
    foreach ($dll in @("msys-2.0.dll", "libgcc_s_seh-1.dll", "libwinpthread-1.dll")) {
        $p = Join-Path $ExtraDllsDir $dll
        if (Test-Path $p) {
            Copy-Item $p (Join-Path $StageDir "bin\$dll") -Force
        }
    }
}

$RtLibCandidates = @(
    (Join-Path $RootDir "dist\windows-x64\lib\libaksum_rt.a"),
    (Join-Path $RootDir "c-compiler\build-win64\libaksum_rt.a"),
    (Join-Path $RootDir "c-compiler\build\libaksum_rt.a")
)
foreach ($rt in $RtLibCandidates) {
    if (Test-Path $rt) {
        Copy-Item $rt (Join-Path $StageDir "lib\libaksum_rt.a") -Force
        break
    }
}

Copy-Item (Join-Path $RootDir "lib\std\*.ak") (Join-Path $StageDir "std") -Force
Copy-Item (Join-Path $RootDir "lib\std\*.ak") (Join-Path $StageDir "lib\std") -Force
Copy-Item (Join-Path $RootDir "c-compiler\runtime\runtime.c") (Join-Path $StageDir "runtime\runtime.c") -Force
Copy-Item (Join-Path $RootDir "c-compiler\include\runtime.h") (Join-Path $StageDir "runtime\runtime.h") -Force

if (Test-Path (Join-Path $RootDir "templates")) {
    Copy-Item (Join-Path $RootDir "templates\*") (Join-Path $StageDir "templates") -Recurse -Force
}
Copy-Item (Join-Path $RootDir "examples\*.ak") (Join-Path $StageDir "examples") -Force
if (Test-Path (Join-Path $RootDir "examples\geez_native")) {
    Copy-Item (Join-Path $RootDir "examples\geez_native") (Join-Path $StageDir "examples\geez_native") -Recurse -Force
    foreach ($cleanDir in @("target", ".aksum")) {
        $p = Join-Path $StageDir "examples\geez_native\$cleanDir"
        if (Test-Path $p) { Remove-Item -Recurse -Force $p }
    }
}
Copy-Item (Join-Path $RootDir "docs\*.md") (Join-Path $StageDir "docs") -Force
if (Test-Path (Join-Path $RootDir "docs\api\*")) {
    Copy-Item (Join-Path $RootDir "docs\api\*") (Join-Path $StageDir "docs\api") -Recurse -Force
}
Copy-Item (Join-Path $RootDir "fonts\*") (Join-Path $StageDir "fonts") -Force
Copy-Item (Join-Path $RootDir "config\*") (Join-Path $StageDir "config") -Force
foreach ($rootFile in @("VERSION", "LICENSE", "RELEASE_NOTES.md")) {
    $rf = Join-Path $RootDir $rootFile
    if (Test-Path $rf) { Copy-Item $rf (Join-Path $StageDir $rootFile) -Force }
}
Copy-Item (Join-Path $PSScriptRoot "install.ps1") (Join-Path $StageDir "install.ps1") -Force
Copy-Item (Join-Path $PSScriptRoot "uninstall.ps1") (Join-Path $StageDir "uninstall.ps1") -Force

Write-Host "Staged Windows AKSUM $Version bundle at: $StageDir"
