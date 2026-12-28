param(
    [string]$Version = "0.2.0",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

if (-not $SkipBuild) {
    Write-Host "[reDS Package] Building Release binary..."
    powershell -ExecutionPolicy Bypass -File ".\build.ps1" -BuildType Release
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed with exit code $LASTEXITCODE"
    }
}

$exePath = "build\reDS.exe"
if (-not (Test-Path $exePath)) {
    throw "Executable not found: $exePath (run without -SkipBuild first)."
}

$releaseDir = "release"
$pkgName = "reDS-v$Version-win64"
$stageDir = Join-Path $releaseDir $pkgName
$zipPath = Join-Path $releaseDir "$pkgName.zip"

if (Test-Path $stageDir) { Remove-Item -Recurse -Force $stageDir }
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null

# Stage ONLY clean distribution artifacts (never ROMs, saves, states, logs, or user config!)
Copy-Item -Path $exePath -Destination (Join-Path $stageDir "reDS.exe")
Copy-Item -Recurse -Path "packs" -Destination (Join-Path $stageDir "packs")

foreach ($doc in @("README.md", "LICENSE", "THIRD_PARTY_NOTICES.md")) {
    if (Test-Path $doc) {
        Copy-Item -Path $doc -Destination (Join-Path $stageDir $doc)
    }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$fullStage = (Resolve-Path $stageDir).Path
$fullZip = [System.IO.Path]::GetFullPath($zipPath)
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $fullStage,
    $fullZip,
    [System.IO.Compression.CompressionLevel]::Optimal,
    $false
)
Remove-Item -Recurse -Force $stageDir

$zipInfo = Get-Item $fullZip
$sizeMB = [math]::Round($zipInfo.Length / 1MB, 2)
Write-Host "[reDS Package] Created: $zipPath ($sizeMB MB)"

$archive = [System.IO.Compression.ZipFile]::OpenRead($zipInfo.FullName)
try {
    Write-Host "[reDS Package] Contents ($($archive.Entries.Count) entries):"
    foreach ($entry in ($archive.Entries | Sort-Object FullName)) {
        Write-Host ("  {0} ({1} bytes)" -f $entry.FullName, $entry.Length)
    }
}
finally {
    $archive.Dispose()
}
