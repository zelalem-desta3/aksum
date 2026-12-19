param(
    [string]$Version = "3.0.1",
    [string]$CompilerExe = "",
    [string]$ExtraDllsDir = ""
)

$ErrorActionPreference = "Stop"
$RootDir = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$DistDir = Join-Path $RootDir "dist"
$StageDir = Join-Path $DistDir "AKSUM-win-stage"

& (Join-Path $PSScriptRoot "stage_windows_bundle.ps1") -Version $Version -CompilerExe $CompilerExe -ExtraDllsDir $ExtraDllsDir

$IsccCandidates = @(
    (Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue),
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles}\Inno Setup 6\ISCC.exe"
)
$Iscc = $IsccCandidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $Iscc) {
    throw "Inno Setup 6 (ISCC.exe) not found. Install via: choco install innosetup -y"
}

$IssPath = Join-Path $PSScriptRoot "aksum.iss"
& $Iscc "/DMyAppVersion=$Version" "/DStageDir=$StageDir" "/DOutputDir=$DistDir" $IssPath
if ($LASTEXITCODE -ne 0) {
    throw "ISCC failed with exit code $LASTEXITCODE"
}

$SetupExe = Join-Path $DistDir "AKSUM-Setup-x64.exe"
$ZipPath = Join-Path $DistDir "aksum-$Version-windows-x64.zip"
if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
Compress-Archive -Path "$StageDir\*" -DestinationPath $ZipPath -Force

foreach ($artifact in @($SetupExe, $ZipPath)) {
    if (Test-Path $artifact) {
        $hash = (Get-FileHash -Path $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
        $name = Split-Path $artifact -Leaf
        "$hash  $name" | Out-File -FilePath "$artifact.sha256" -Encoding ascii -NoNewline
        Write-Host "Artifact ready: $artifact (sha256=$hash)"
    }
}
