# Packages a clean, asset-free Windows x86 release zip for GitHub Releases & RecompLauncher.
# Contains ZERO copyrighted retail game assets and ZERO user beastwars.ini configs.
param(
    [string]$Version = "0.2.0",
    [switch]$ScanVT
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$stage = Join-Path $root "build\release_stage"
$zipName = "beast-wars-recomp-$Version-windows-x86.zip"
$zipPath = Join-Path $root "build\$zipName"

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$required = @(
    @{ Src = "build\bw_launcher.exe";     Dst = "bw_launcher.exe" },
    @{ Src = "build\BWD3D16R.DLL";        Dst = "BWD3D16R.DLL" },
    @{ Src = "build\bw_mp_core.dll";      Dst = "bw_mp_core.dll" },
    @{ Src = "build\WINPLAY.DLL";         Dst = "WINPLAY.DLL" },
    @{ Src = "build\WINSTR.DLL";          Dst = "WINSTR.DLL" },
    @{ Src = "build\SDL2.dll";            Dst = "SDL2.dll" },
    @{ Src = "build\OpenAL32.dll";        Dst = "OpenAL32.dll" },
    @{ Src = "recomplauncher.json";       Dst = "recomplauncher.json" },
    @{ Src = "LICENSE";                   Dst = "LICENSE" },
    @{ Src = "THIRD_PARTY_NOTICES.md";    Dst = "THIRD_PARTY_NOTICES.md" },
    @{ Src = "README.md";                 Dst = "README.md" }
)

foreach ($item in $required) {
    $srcPath = Join-Path $root $item.Src
    if (-not (Test-Path $srcPath)) {
        throw "Missing required release file: $srcPath"
    }
    Copy-Item -Force $srcPath (Join-Path $stage $item.Dst)
}

# Strip debug symbols cleanly (use --strip-unneeded on DLLs to preserve export tables)
$stripExe = Join-Path $root "third_party\mingw32\bin\strip.exe"
if (-not (Test-Path $stripExe)) {
    $stripCmd = Get-Command strip.exe -ErrorAction SilentlyContinue
    if ($stripCmd) { $stripExe = $stripCmd.Source } else { $stripExe = $null }
}
if ($stripExe) {
    # Only strip MinGW DLLs (--strip-unneeded preserves export tables); Release builds already strip bw_launcher.exe
    # and MSVC-built bw_launcher.exe must NOT be touched by GNU strip.exe.
    foreach ($dll in @("BWD3D16R.DLL", "bw_mp_core.dll", "WINPLAY.DLL", "WINSTR.DLL")) {
        & $stripExe --strip-unneeded (Join-Path $stage $dll)
    }
}

# Asset-cleanliness & config-safety audit (zero retail assets, zero beastwars.ini, zero logs)
$forbiddenExt = @(".ini", ".log", ".mwd", ".bin", ".cue", ".iso", ".rpl", ".str", ".vlo", ".wad", ".sav")
$stagedFiles = Get-ChildItem -Recurse -File $stage
foreach ($f in $stagedFiles) {
    if ($forbiddenExt -contains $f.Extension.ToLowerInvariant() -or $f.Name -ieq "BW.EXE") {
        throw "CLEAN-ROOM AUDIT FAILED: forbidden file found in release stage: $($f.FullName)"
    }
}

# Verify bw_mp_core.dll static imports strictly KERNEL32.dll + msvcrt/UCRT & run VirusTotal Hygiene Gate
$objdump = Join-Path $root "third_party\mingw32\bin\objdump.exe"
if (-not (Test-Path $objdump)) {
    $odCmd = Get-Command objdump.exe -ErrorAction SilentlyContinue
    if ($odCmd) { $objdump = $odCmd.Source } else { $objdump = $null }
}
if ($objdump) {
    $coreImports = (& $objdump -p (Join-Path $stage "bw_mp_core.dll") | Select-String "DLL Name:").ForEach({ $_.Line.Trim() })
    Write-Host "bw_mp_core.dll static imports:" ($coreImports -join ", ")
    foreach ($imp in $coreImports) {
        if ($imp -notmatch "KERNEL32\.dll|msvcrt\.dll|api-ms-win-crt-.*\.dll") {
            throw "DLL HYGIENE FAILED: unexpected static import in bw_mp_core.dll: $imp"
        }
    }

    # VirusTotal / AV Heuristic Hygiene Gate across ALL custom binaries:
    #   1. Zero cross-process injection / process-hollowing APIs
    #   2. Embedded VERSIONINFO resource (.rsrc) present on every custom binary
    $forbiddenApis = @(
        "WriteProcessMemory", "ReadProcessMemory", "VirtualAllocEx", "VirtualProtectEx",
        "CreateRemoteThread", "NtUnmapViewOfSection", "QueueUserAPC", "SetThreadContext",
        "ResumeThread", "OpenProcess"
    )
    $customBins = @("bw_launcher.exe", "BWD3D16R.DLL", "bw_mp_core.dll", "WINPLAY.DLL", "WINSTR.DLL")
    foreach ($bin in $customBins) {
        $bp = Join-Path $stage $bin
        $peDump = (& $objdump -p $bp) -join "`n"
        foreach ($api in $forbiddenApis) {
            if ($peDump -match "\b$api\b") {
                throw "VT HYGIENE FAILED: $bin imports AV-flagged cross-process API '$api'!"
            }
        }
        $verInfo = (Get-Item $bp).VersionInfo
        if (-not $verInfo.FileVersion) {
            throw "VT HYGIENE FAILED: $bin is missing VERSIONINFO metadata!"
        }
    }
    $launcherBytes = [System.IO.File]::ReadAllText((Join-Path $stage "bw_launcher.exe"), [System.Text.Encoding]::ASCII)
    if ($launcherBytes -notmatch "asInvoker") {
        throw "VT HYGIENE FAILED: bw_launcher.exe is missing embedded asInvoker UAC manifest!"
    }
    Write-Host "VT Hygiene Gate PASSED: 0 cross-process APIs, VERSIONINFO on all 5 binaries, asInvoker manifest verified."
}

Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zipPath -CompressionLevel Optimal
$hash = (Get-FileHash -Algorithm SHA256 $zipPath).Hash
Write-Host "Created clean release package: $zipPath"
Write-Host "SHA-256: $hash"
Get-Item $zipPath | Select-Object Name, @{Name="MB";Expression={[math]::Round($_.Length/1MB,2)}}

if ($ScanVT) {
    $vtScript = Join-Path $root "tools\vt_scan.py"
    Write-Host "Running live VirusTotal v3 scan on $zipName..."
    & python $vtScript $zipPath
    if ($LASTEXITCODE -ne 0) {
        throw "VIRUSTOTAL GATE FAILED: release zip was flagged (exit=$LASTEXITCODE)."
    }
}
