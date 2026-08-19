<#
.SYNOPSIS
  Install the current tree as the Windows REAPER extension (endpoint deploy).

.DESCRIPTION
  Linux deploy.sh updates Hermes/MCP on the server. This script updates the
  Windows REAPER plugin only:

    git (optional -Pull) → quit REAPER if needed → cmake build/copy → ping

  It does not touch Tailscale, Hermes, Telegram, or the Command IR bind
  address. The C++ socket stays 127.0.0.1:19847.

  This music PC is usually the editor, so git pull is opt-in. Default is
  rebuild the working tree that Cursor already has.

.PARAMETER QuitReaper
  Stop a running REAPER so the DLL can be replaced. Without this switch a
  running REAPER aborts the deploy (unsaved projects are not killed).

.PARAMETER NoStart
  After quitting REAPER, do not start it again.

.PARAMETER StartReaper
  Start REAPER after the copy even if it was not running before.

.PARAMETER Pull
  git fetch + pull --ff-only. Refuses unexpected dirty tracked files.

.PARAMETER Port
  Command IR port (default 19847).
#>
[CmdletBinding()]
param(
    [switch]$QuitReaper,
    [switch]$NoStart,
    [switch]$StartReaper,
    [switch]$Pull,
    [int]$Port = 19847
)

$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
Set-Location $Root

function Write-Info($message) { Write-Host $message }
function Write-Err($message) { Write-Host $message -ForegroundColor Red }

function Get-ExpectedVersion {
    $header = Join-Path $Root "src\utility\version.h"
    $text = Get-Content -LiteralPath $header -Raw
    $match = [regex]::Match($text, 'kExtensionVersion\s*=\s*"([^"]+)"')
    if (-not $match.Success) {
        throw "Could not read kExtensionVersion from src\utility\version.h"
    }
    return $match.Groups[1].Value
}

function Get-ReaperProcesses {
    return @(Get-Process -Name reaper -ErrorAction SilentlyContinue)
}

function Get-PluginDir {
    if ($env:REAPER_RESOURCE_PATH) {
        return Join-Path $env:REAPER_RESOURCE_PATH "UserPlugins"
    }
    return Join-Path $env:APPDATA "REAPER\UserPlugins"
}

function Test-FileWritable($path) {
    if (-not (Test-Path -LiteralPath $path)) {
        return $true
    }
    try {
        $stream = [System.IO.File]::Open($path, "Open", "ReadWrite", "None")
        $stream.Close()
        return $true
    } catch {
        return $false
    }
}

function Wait-FileWritable($path, $seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        if (Test-FileWritable $path) {
            return $true
        }
        Start-Sleep -Milliseconds 250
    }
    return (Test-FileWritable $path)
}

function Stop-ReaperForDeploy {
    $procs = Get-ReaperProcesses
    if ($procs.Count -eq 0) {
        return
    }
    Write-Info "Stopping REAPER (save the project first; -QuitReaper will close it)."
    foreach ($proc in $procs) {
        try {
            $proc.CloseMainWindow() | Out-Null
        } catch {
        }
    }
    $waitUntil = (Get-Date).AddSeconds(12)
    while ((Get-Date) -lt $waitUntil -and (Get-ReaperProcesses).Count -gt 0) {
        Start-Sleep -Milliseconds 400
    }
    $left = Get-ReaperProcesses
    if ($left.Count -gt 0) {
        Write-Info "REAPER still running; forcing exit."
        $left | Stop-Process -Force
    }
    $hardUntil = (Get-Date).AddSeconds(10)
    while ((Get-Date) -lt $hardUntil -and (Get-ReaperProcesses).Count -gt 0) {
        Start-Sleep -Milliseconds 250
    }
    if ((Get-ReaperProcesses).Count -gt 0) {
        throw "REAPER did not exit. Close it and re-run."
    }
}

function Find-VcVars {
    if ($env:REAPER_AI_VCVARS -and (Test-Path -LiteralPath $env:REAPER_AI_VCVARS)) {
        return $env:REAPER_AI_VCVARS
    }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $install = @(
            & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
                Where-Object { $_ }
        ) | Select-Object -First 1
        if ($install) {
            $bat = Join-Path $install.Trim() "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path -LiteralPath $bat) {
                return $bat
            }
        }
    }
    $known = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
        "${env:ProgramFiles}\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    )
    foreach ($path in $known) {
        if (Test-Path -LiteralPath $path) {
            return $path
        }
    }
    throw "vcvars64.bat not found. Install VS Build Tools or set REAPER_AI_VCVARS."
}

function Find-ReaperExe {
    if ($env:REAPER_EXE -and (Test-Path -LiteralPath $env:REAPER_EXE)) {
        return $env:REAPER_EXE
    }
    $candidates = @()
    if ($env:REAPER_RESOURCE_PATH) {
        $candidates += Join-Path $env:REAPER_RESOURCE_PATH "reaper.exe"
        $parent = Split-Path -Parent $env:REAPER_RESOURCE_PATH
        if ($parent) {
            $candidates += Join-Path $parent "reaper.exe"
        }
    }
    $candidates += @(
        "${env:ProgramFiles}\REAPER (x64)\reaper.exe",
        "${env:ProgramFiles}\REAPER\reaper.exe"
    )
    foreach ($path in $candidates) {
        if ($path -and (Test-Path -LiteralPath $path)) {
            return $path
        }
    }
    $found = Get-Command reaper.exe -ErrorAction SilentlyContinue
    if ($found) {
        return $found.Source
    }
    return $null
}

function Invoke-CommandPing {
    param([int]$WaitSeconds = 0)
    $deadline = (Get-Date).AddSeconds($WaitSeconds)
    $last = $null
    do {
        try {
            $client = New-Object System.Net.Sockets.TcpClient
            $client.ReceiveTimeout = 2000
            $client.SendTimeout = 2000
            $client.Connect("127.0.0.1", $Port)
            $stream = $client.GetStream()
            $payload = [Text.Encoding]::UTF8.GetBytes("{`"requestId`":`"win_deploy_ping`",`"command`":{`"type`":`"ping`"}}`n")
            $stream.Write($payload, 0, $payload.Length)
            $buf = New-Object byte[] 4096
            $n = $stream.Read($buf, 0, $buf.Length)
            $text = [Text.Encoding]::UTF8.GetString($buf, 0, $n)
            $client.Close()
            $match = [regex]::Match($text, '"version"\s*:\s*"([^"]+)"')
            $ok = $text -match '"ok"\s*:\s*true'
            if ($ok -and $match.Success) {
                return @{ Ok = $true; Version = $match.Groups[1].Value; Raw = $text }
            }
            $last = $text
        } catch {
            $last = $_.Exception.Message
        }
        if ((Get-Date) -ge $deadline) {
            break
        }
        Start-Sleep -Milliseconds 400
    } while ((Get-Date) -lt $deadline)
    return @{ Ok = $false; Version = $null; Raw = $last }
}

function Invoke-GitPull {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
        throw "git not found; cannot -Pull."
    }
    git -C $Root rev-parse --is-inside-work-tree 2>$null | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Not a git repository."
    }
    $porcelain = git -C $Root status --porcelain
    $unexpected = @()
    foreach ($line in @($porcelain)) {
        if ([string]::IsNullOrWhiteSpace($line)) {
            continue
        }
        $path = $line.Substring(3).Trim().Replace("\", "/")
        if ($path -match '^\.venv($|/)' -or $path -match '^\.env' -or $path -match '\.log$' -or $path -match '__pycache__' -or $path -match '\.pyc$') {
            continue
        }
        $unexpected += $line
    }
    if ($unexpected.Count -gt 0) {
        Write-Err "Refuse to pull over unexpected local modifications:"
        $unexpected | ForEach-Object { Write-Err "  $_" }
        throw "Working tree is dirty. Commit, stash, or omit -Pull."
    }
    $old = (git -C $Root rev-parse --short HEAD).Trim()
    $branch = $env:REAPER_AI_BRANCH
    if (-not $branch) {
        $branch = (git -C $Root rev-parse --abbrev-ref HEAD).Trim()
    }
    git -C $Root remote get-url origin 2>$null | Out-Null
    if ($LASTEXITCODE -eq 0) {
        git -C $Root fetch origin
        if ($LASTEXITCODE -ne 0) {
            throw "git fetch failed."
        }
        git -C $Root show-ref --verify --quiet "refs/remotes/origin/$branch"
        if ($LASTEXITCODE -eq 0) {
            git -C $Root pull --ff-only origin $branch
        } else {
            git -C $Root pull --ff-only
        }
        if ($LASTEXITCODE -ne 0) {
            throw "git pull --ff-only failed."
        }
    } else {
        Write-Info "No git remote 'origin'; skipping fetch/pull."
    }
    $new = (git -C $Root rev-parse --short HEAD).Trim()
    Write-Info "Repo:"
    Write-Info "old: $old"
    Write-Info "new: $new"
}

Write-Info "REAPER AI Windows endpoint deploy"
Write-Info "C++ Command IR remains 127.0.0.1:$Port"
Write-Info "Tailscale / Hermes / Telegram: NOT TOUCHED"
Write-Info ""

$expected = Get-ExpectedVersion
Write-Info "Expected extension version: $expected"

$wasRunning = (Get-ReaperProcesses).Count -gt 0
if ($wasRunning) {
    if (-not $QuitReaper) {
        throw "REAPER is running and has the plugin locked. Save, then re-run with -QuitReaper."
    }
    Stop-ReaperForDeploy
}

$dllDest = Join-Path (Get-PluginDir) "reaper_production_os.dll"
if (-not (Wait-FileWritable $dllDest 15)) {
    throw "Plugin DLL is still locked: $dllDest"
}

if ($Pull) {
    Invoke-GitPull
    $expected = Get-ExpectedVersion
    Write-Info "Expected extension version after pull: $expected"
} else {
    Write-Info "Git pull: SKIPPED (pass -Pull on a consume-only Windows box)"
}

$vcvars = Find-VcVars
Write-Info "vcvars: $vcvars"
cmd.exe /c "`"$vcvars`" && cmake -S . -B build -G `"NMake Makefiles`" -DCMAKE_BUILD_TYPE=Release && cmake --build build"
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure/build failed with exit $LASTEXITCODE"
}

$built = Join-Path $Root "build\reaper_production_os.dll"
if (-not (Test-Path -LiteralPath $built)) {
    throw "Build did not produce $built"
}
if (-not (Test-Path -LiteralPath $dllDest)) {
    Write-Info "POST_BUILD copy missing; copying DLL to $dllDest"
    New-Item -ItemType Directory -Force -Path (Split-Path $dllDest) | Out-Null
    Copy-Item -LiteralPath $built -Destination $dllDest -Force
}

Write-Info "Plugin: $dllDest"

$scriptSrc = Join-Path $Root "reascripts\reaper_ai\write_midi.lua"
$scriptDir = Join-Path (Split-Path (Get-PluginDir)) "Scripts\reaper_ai"
$scriptDest = Join-Path $scriptDir "write_midi.lua"
if (Test-Path -LiteralPath $scriptSrc) {
    New-Item -ItemType Directory -Force -Path $scriptDir | Out-Null
    Copy-Item -LiteralPath $scriptSrc -Destination $scriptDest -Force
    Write-Info "ReaScript: $scriptDest"
} else {
    Write-Err "Missing $scriptSrc"
}

$shouldStart = $false
if ($StartReaper) {
    $shouldStart = $true
} elseif ($wasRunning -and -not $NoStart) {
    $shouldStart = $true
}

if ($shouldStart) {
    $exe = Find-ReaperExe
    if (-not $exe) {
        throw "Built the plugin but could not find reaper.exe. Set REAPER_EXE or start REAPER yourself."
    }
    Write-Info "Starting REAPER: $exe"
    Start-Process -FilePath $exe
    $ping = Invoke-CommandPing -WaitSeconds 45
    if (-not $ping.Ok) {
        throw "REAPER started but 127.0.0.1:$Port did not answer ping. $($ping.Raw)"
    }
    if ($ping.Version -ne $expected) {
        throw "Loaded extension version $($ping.Version) != $expected. REAPER may still have the old DLL."
    }
    Write-Info "localhost command endpoint: 127.0.0.1:$Port version $expected"
} else {
    $ping = Invoke-CommandPing -WaitSeconds 0
    if ($ping.Ok) {
        if ($ping.Version -ne $expected) {
            throw "REAPER is still serving $($ping.Version); expected $expected. Restart REAPER."
        }
        Write-Info "localhost command endpoint: 127.0.0.1:$Port version $expected"
    } else {
        Write-Info "Plugin copied. Start REAPER to load $expected (127.0.0.1:$Port is offline)."
    }
}

Write-Info ""
Write-Info "Tailscale: NOT TOUCHED"
Write-Info "Hermes: NOT TOUCHED"
Write-Info "Telegram: NOT TOUCHED"
Write-Info ""
Write-Info "DEPLOYMENT SUCCESSFUL"
Write-Info "Windows REAPER plugin: $expected"
