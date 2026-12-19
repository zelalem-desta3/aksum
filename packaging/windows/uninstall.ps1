param(
    [string]$Prefix = "$env:LOCALAPPDATA\Programs\AKSUM",
    [switch]$Purge = $false
)

$ErrorActionPreference = "Stop"
$Resolved = [System.IO.Path]::GetFullPath($Prefix)
$Unsafe = @("C:\", "C:\Windows", "C:\Program Files", $env:USERPROFILE, $env:LOCALAPPDATA)
if ($Unsafe -contains $Resolved.TrimEnd('\')) {
    throw "Refusing unsafe uninstall prefix: $Resolved"
}

$BinDir = Join-Path $Resolved "bin"
$cur = [Environment]::GetEnvironmentVariable("Path", "User")
if ($cur) {
    $parts = $cur -split ';' | Where-Object { $_ -ne "" -and ($_ -ine $BinDir) }
    [Environment]::SetEnvironmentVariable("Path", ($parts -join ';'), "User")
}
if ([Environment]::GetEnvironmentVariable("AKSUM_HOME", "User") -ieq $Resolved) {
    [Environment]::SetEnvironmentVariable("AKSUM_HOME", $null, "User")
}

if (Test-Path $Resolved) {
    Remove-Item -Recurse -Force $Resolved
}
if ($Purge -and (Test-Path (Join-Path $env:USERPROFILE ".aksum"))) {
    Remove-Item -Recurse -Force (Join-Path $env:USERPROFILE ".aksum")
}
Write-Host "Uninstalled AKSUM from $Resolved"
