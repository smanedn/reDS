param(
    [string]$BuildType = "Release",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$vsRoots = @(
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools",
    "C:\Program Files\Microsoft Visual Studio\18\Community",
    "C:\Program Files\Microsoft Visual Studio\2022\Community"
)

$msvcDir = $null
$cmakeBin = $null
$ninjaBin = $null

foreach ($root in $vsRoots) {
    if (Test-Path "$root\VC\Tools\MSVC") {
        $ver = Get-ChildItem "$root\VC\Tools\MSVC" -Directory | Sort-Object Name -Descending | Select-Object -First 1
        if ($ver -and (Test-Path "$($ver.FullName)\bin\Hostx64\x64\cl.exe")) {
            $msvcDir = $ver.FullName
            $cmakeCand = "$root\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
            $ninjaCand = "$root\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
            if (Test-Path $cmakeCand) { $cmakeBin = $cmakeCand }
            if (Test-Path $ninjaCand) { $ninjaBin = $ninjaCand }
            break
        }
    }
}

if (-not $msvcDir) { throw "MSVC x64 toolchain not found." }
if (-not $cmakeBin) { $cmakeBin = (Get-Command cmake).Source }
if (-not $ninjaBin) { $ninjaBin = (Get-Command ninja).Source }

$sdkRoot = "C:\Program Files (x86)\Windows Kits\10"
$sdkVer = (Get-ChildItem "$sdkRoot\Include" -Directory | Sort-Object Name -Descending | Select-Object -First 1).Name
if (-not $sdkVer) { throw "Windows 10/11 SDK not found." }

$msvcBin = "$msvcDir\bin\Hostx64\x64"
$sdkBin = "$sdkRoot\bin\$sdkVer\x64"

$env:PATH = "$msvcBin;$sdkBin;$(Split-Path $cmakeBin);$(Split-Path $ninjaBin);$env:PATH"
$env:INCLUDE = "$msvcDir\include;$sdkRoot\Include\$sdkVer\ucrt;$sdkRoot\Include\$sdkVer\shared;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\winrt"
$env:LIB = "$msvcDir\lib\x64;$sdkRoot\Lib\$sdkVer\ucrt\x64;$sdkRoot\Lib\$sdkVer\um\x64"

Write-Host "[reDS] Using MSVC: $msvcDir"
Write-Host "[reDS] Using WinSDK: $sdkVer"

if ($Clean -and (Test-Path "build")) {
    Remove-Item -Recurse -Force "build"
}
if (-not (Test-Path "build")) {
    New-Item -ItemType Directory -Path "build" | Out-Null
}

$cfgLog = "build\cmake_cfg.log"
$cfgErr = "build\cmake_cfg.err"

$cfgArgs = "-S . -B build -G Ninja -DCMAKE_BUILD_TYPE=$BuildType -DCMAKE_POLICY_DEFAULT_CMP0141=NEW -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT= `"-DCMAKE_C_COMPILER=$msvcBin\cl.exe`" `"-DCMAKE_CXX_COMPILER=$msvcBin\cl.exe`" `"-DCMAKE_ASM_MASM_COMPILER=$msvcBin\ml64.exe`" `"-DCMAKE_MAKE_PROGRAM=$ninjaBin`""
$p1 = Start-Process -FilePath $cmakeBin -ArgumentList $cfgArgs -NoNewWindow -PassThru -RedirectStandardOutput $cfgLog -RedirectStandardError $cfgErr
$null = $p1.Handle
$p1.WaitForExit()
if ($p1.ExitCode -ne 0) {
    Get-Content $cfgLog -ErrorAction SilentlyContinue
    Get-Content $cfgErr -ErrorAction SilentlyContinue
    exit $p1.ExitCode
}

$p2 = Start-Process -FilePath $ninjaBin -ArgumentList "-C build" -NoNewWindow -PassThru
$null = $p2.Handle
$p2.WaitForExit()
if ($p2.ExitCode -ne 0) { exit $p2.ExitCode }

Write-Host "[reDS] Build succeeded: build\reDS.exe"
