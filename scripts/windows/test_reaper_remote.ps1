<#
.SYNOPSIS
  Verify Windows REAPER + localhost Command IR + private Tailscale forwarding.
#>
[CmdletBinding()]
param(
    [int]$Port = 19847
)

$ErrorActionPreference = "Continue"
$failed = 0

function Check($ok, $name, $detail) {
    if ($ok) {
        Write-Host "OK    $name $detail"
    } else {
        Write-Host "FAIL  $name $detail" -ForegroundColor Red
        $script:failed++
    }
}

Write-Host "REAPER remote bridge test"
Write-Host ""

$pluginDir = Join-Path $env:APPDATA "REAPER\UserPlugins"
$dll = Join-Path $pluginDir "reaper_production_os.dll"
Check (Test-Path $dll) "REAPER extension file" $dll

$reaper = Get-Process -Name reaper -ErrorAction SilentlyContinue
Check ($null -ne $reaper) "REAPER process" $(if ($reaper) { "pid $($reaper.Id)" } else { "not running" })

$localOk = $false
try {
    $client = New-Object System.Net.Sockets.TcpClient
    $client.ReceiveTimeout = 2000
    $client.SendTimeout = 2000
    $client.Connect("127.0.0.1", $Port)
    $stream = $client.GetStream()
    $payload = [Text.Encoding]::UTF8.GetBytes("{`"requestId`":`"health_ping`",`"command`":{`"type`":`"ping`"}}`n")
    $stream.Write($payload, 0, $payload.Length)
    $buf = New-Object byte[] 4096
    $n = $stream.Read($buf, 0, $buf.Length)
    $text = [Text.Encoding]::UTF8.GetString($buf, 0, $n)
    $localOk = $text -match '"ok"\s*:\s*true'
    $client.Close()
} catch {
    $text = $_.Exception.Message
}
Check $localOk "localhost command endpoint" $(if ($localOk) { "127.0.0.1:$Port ping ok" } else { $text })

$ts = Get-Command tailscale -ErrorAction SilentlyContinue
Check ($null -ne $ts) "Tailscale CLI" $(if ($ts) { $ts.Source } else { "missing" })

$tsIp = $null
if ($ts) {
    & tailscale status 2>$null | Out-Null
    $tsUp = ($LASTEXITCODE -eq 0)
    Check $tsUp "Tailscale connected" ""
    if ($tsUp) {
        $tsIp = (& tailscale ip -4 | Select-Object -First 1).Trim()
        Check ($tsIp -ne "") "Tailscale IPv4" $tsIp
    }
}

$serveText = ""
if ($ts) {
    $serveText = (& tailscale serve status 2>&1 | Out-String)
}
$portproxy = (& netsh interface portproxy show v4tov4 2>$null | Out-String)
$forwarded = ($serveText -match "$Port") -or ($portproxy -match "$Port")
Check $forwarded "private forwarding configured" $(if ($forwarded) { "serve or portproxy mentions $Port" } else { "run setup_reaper_remote.ps1 -Apply" })

$funnel = ""
if ($ts) {
    $funnel = (& tailscale funnel status 2>&1 | Out-String)
}
if ($funnel -match "Funnel on") {
    Write-Host "WARN  Tailscale Funnel appears ON. Do not use Funnel for REAPER." -ForegroundColor Yellow
}

$remoteOk = $false
if ($tsIp -and $forwarded) {
    try {
        $c = New-Object System.Net.Sockets.TcpClient
        $c.ReceiveTimeout = 2000
        $c.Connect($tsIp, $Port)
        $remoteOk = $c.Connected
        $c.Close()
    } catch {
        $remoteOk = $false
    }
}
Check $remoteOk "remote endpoint ready" $(if ($remoteOk) { "$tsIp`:$Port" } else { "Linux will see WINDOWS REAPER ENDPOINT: OFFLINE until this passes" })

Write-Host ""
if ($failed -gt 0) {
    Write-Host "FAILED checks: $failed"
    exit 1
}
Write-Host "All Windows remote-bridge checks passed."
exit 0
