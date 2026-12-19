param(
    [string]$Prefix = "$env:LOCALAPPDATA\Programs\AKSUM",
    [switch]$AddToPath = $true
)

$ErrorActionPreference = "Stop"
$SrcDir = $PSScriptRoot
if (-not (Test-Path (Join-Path $SrcDir "bin\aksum.exe"))) {
    throw "AKSUM Windows binaries missing under $SrcDir\bin"
}

New-Item -ItemType Directory -Force -Path $Prefix | Out-Null
foreach ($sub in @("bin", "lib", "std", "runtime", "templates", "examples", "docs", "fonts", "config")) {
    $src = Join-Path $SrcDir $sub
    if (Test-Path $src) {
        Copy-Item $src (Join-Path $Prefix $sub) -Recurse -Force
    }
}
foreach ($rf in @("VERSION", "LICENSE", "RELEASE_NOTES.md", "uninstall.ps1")) {
    $p = Join-Path $SrcDir $rf
    if (Test-Path $p) { Copy-Item $p (Join-Path $Prefix $rf) -Force }
}

[Environment]::SetEnvironmentVariable("AKSUM_HOME", $Prefix, "User")
if ($AddToPath) {
    $BinDir = Join-Path $Prefix "bin"
    $cur = [Environment]::GetEnvironmentVariable("Path", "User")
    if (-not $cur) { $cur = "" }
    $parts = $cur -split ';' | Where-Object { $_ -ne "" }
    if ($parts -notcontains $BinDir) {
        $newPath = (@($parts) + $BinDir) -join ';'
        [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
    }
    if (($env:PATH -split ';') -notcontains $BinDir) {
        $env:PATH = "$BinDir;$env:PATH"
    }
}

& (Join-Path $Prefix "bin\aksum.exe") --version
Write-Host "Installed AKSUM to $Prefix"
