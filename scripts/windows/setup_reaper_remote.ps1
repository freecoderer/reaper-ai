<#
.SYNOPSIS
  Private Tailscale forwarder: tailnet TCP 19847 -> local REAPER Command IR.

.DESCRIPTION
  The C++ extension stays bound to 127.0.0.1:19847 (localhost only).
  This script does NOT enable Tailscale Funnel and does NOT expose REAPER
  to the public Internet.

  Preferred path:
    tailscale serve --bg --tcp 19847 tcp://127.0.0.1:19847

  That is tailnet-only. Linux MCP should set REAPER_HOST to this PC's
  Tailscale IP or MagicDNS name, and REAPER_PORT=19847.

  This script does not silently change Windows Firewall. Pass
  -ExplainFirewall to print the implications. Pass -AllowFirewall only
  if you also pass -UsePortProxy and understand the rule being added.

.PARAMETER UsePortProxy
  Fall back to netsh interface portproxy (listens on the Tailscale IPv4).
  Requires elevation. Prefer Tailscale Serve.

.PARAMETER AllowFirewall
  With -UsePortProxy, add a Windows Firewall rule scoped to the Tailscale
  IPv4 for TCP 19847. Never used for Funnel/public exposure.

.PARAMETER ExplainFirewall
  Print firewall notes and exit 0 after showing the plan (unless -Apply).

.PARAMETER Apply
  Actually configure Serve or portproxy. Without -Apply the script is dry-run.
#>
[CmdletBinding()]
param(
    [switch]$UsePortProxy,
    [switch]$AllowFirewall,
    [switch]$ExplainFirewall,
    [switch]$Apply,
    [int]$Port = 19847
)

$ErrorActionPreference = "Stop"

function Write-Info($message) { Write-Host $message }
function Write-Warn($message) { Write-Host "WARN: $message" -ForegroundColor Yellow }

Write-Info "REAPER remote bridge (Tailscale private only)"
Write-Info "C++ Command IR remains 127.0.0.1:$Port"
Write-Info "This will NOT run 'tailscale funnel' (public Internet)."
Write-Info ""

if ($ExplainFirewall -or $AllowFirewall -or $UsePortProxy) {
    Write-Info @"
Firewall notes
--------------
- Tailscale Serve typically accepts tailnet traffic inside the Tailscale
  interface. You usually do NOT need a Windows Firewall hole for Serve.
- netsh portproxy listens on the Tailscale IPv4. Windows Firewall may then
  need an inbound TCP $Port allow rule. If you pass -AllowFirewall, this
  script adds a rule named 'REAPER AI Tailscale Command IR' scoped to that
  Tailscale IPv4. It does not enable Public profile wildcards.
- Do not create a rule for 0.0.0.0/0 or the Public Internet NIC.
- Do not use Tailscale Funnel. Funnel is public.
"@
}

$tailscale = Get-Command tailscale -ErrorAction SilentlyContinue
if (-not $tailscale) {
    throw "tailscale.exe not found. Install Tailscale and sign in first."
}

$tsStatus = & tailscale status 2>&1
if ($LASTEXITCODE -ne 0) {
    throw "tailscale is not connected:`n$tsStatus"
}

$tsIp = (& tailscale ip -4 | Select-Object -First 1).Trim()
if (-not $tsIp) {
    throw "Could not read Tailscale IPv4."
}
Write-Info "Tailscale IPv4: $tsIp"

try {
    $tcp = New-Object System.Net.Sockets.TcpClient
    $tcp.Connect("127.0.0.1", $Port)
    $tcp.Close()
    Write-Info "localhost:$Port is accepting connections (start REAPER first if this was a surprise)."
} catch {
    Write-Warn "localhost:$Port is not accepting connections. Start REAPER with the extension loaded before Linux will succeed."
}

if (-not $Apply) {
    Write-Info ""
    Write-Info "Dry run. Re-run with -Apply to configure Tailscale Serve:"
    Write-Info "  tailscale serve --bg --tcp $Port tcp://127.0.0.1:$Port"
    Write-Info "Linux .env:"
    Write-Info "  REAPER_HOST=$tsIp"
    Write-Info "  REAPER_PORT=$Port"
    return
}

if ($UsePortProxy) {
    Write-Warn "Using netsh portproxy instead of Tailscale Serve."
    netsh interface portproxy add v4tov4 listenaddress=$tsIp listenport=$Port connectaddress=127.0.0.1 connectport=$Port
    if ($AllowFirewall) {
        $ruleName = "REAPER AI Tailscale Command IR"
        $existing = Get-NetFirewallRule -DisplayName $ruleName -ErrorAction SilentlyContinue
        if (-not $existing) {
            New-NetFirewallRule -DisplayName $ruleName -Direction Inbound -Protocol TCP `
                -LocalPort $Port -LocalAddress $tsIp -Action Allow | Out-Null
            Write-Info "Added firewall rule '$ruleName' for $tsIp TCP $Port only."
        } else {
            Write-Info "Firewall rule '$ruleName' already exists."
        }
    } else {
        Write-Warn "Portproxy configured without a firewall change. If Linux cannot connect, re-run with -AllowFirewall after reading -ExplainFirewall."
    }
} else {
    $funnel = & tailscale funnel status 2>&1
    if ($funnel -match "Funnel on") {
        Write-Warn "Funnel appears enabled. This script will not disable it, and it must not be used for REAPER."
    }
    & tailscale serve --bg --tcp $Port "tcp://127.0.0.1:$Port"
    if ($LASTEXITCODE -ne 0) {
        throw "tailscale serve failed. Try: tailscale serve --bg --tcp $Port tcp://127.0.0.1:$Port"
    }
    Write-Info "Tailscale Serve TCP $Port -> 127.0.0.1:$Port (tailnet only)"
}

Write-Info ""
Write-Info "Linux REAPER_HOST=$tsIp REAPER_PORT=$Port"
Write-Info "Hermes Desktop URL: http://<linux-tailscale-ip>:9119  (not this Windows port)"
