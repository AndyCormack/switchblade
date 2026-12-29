#requires -Version 7.3
param(
    [Diagnostics.Process]$Old,
    [Parameter(Mandatory)][string]$Version
)

$ErrorActionPreference = 'Stop'
$folder = Join-Path $HOME 'Dropbox\Windows\Programs\Switchblade'
$cli = "$folder\switchblade.com"
$exe = "$folder\switchblade.exe"
$env:SWITCHBLADE_HOME = $null

function Get-ReleaseStatus {
    $reply = & $cli ctl status | ConvertFrom-Json
    if ($reply.ok -and $reply.data.running -and $reply.data.channel -eq 'local' -and
        !$reply.data.demo -and !$reply.data.headless) { return $reply.data }
}

$env:SWITCHBLADE_CONTROL_SOCK = $null
# Keep the deploy lock until the old instance exits. Never force a quit.
$waiting = $false
$reply = $null
while ($Old -and !$Old.HasExited) {
    $state = Get-ReleaseStatus
    if ($Old.HasExited) { break }
    if (!$state -or $state.visible -isnot [bool]) { throw 'Cannot confirm the running release.' }
    $copies = @(Get-Process -Name switchblade -ErrorAction SilentlyContinue)
    if ($Old.HasExited) { break }
    if ($copies.Count -ne 1 -or $copies[0].Id -ne $Old.Id) { return }
    if (!$state.visible) {
        # The first portable release predates conditional quit.
        $legacy = $state.version -eq '0.1.4-fork.3ea36a5f2'
        if (!$legacy -or $state.mode -eq 'root') {
            $op = if ($legacy) { 'quit' } else { 'quit-if-idle' }
            $reply = & $cli ctl $op | ConvertFrom-Json
            if (!$reply.ok -or $reply.data.quitting -isnot [bool]) { throw 'Conditional quit failed.' }
            if ($reply.data.quitting) { break }
        }
    }
    if (!$waiting) {
        Write-Host 'Waiting for Switchblade to hide and finish its draft resume period.'
        $waiting = $true
    }
    Start-Sleep -Seconds 2
}
if ($Old -and !$Old.HasExited) {
    if (!$reply.data.quitting) { return }
    if (!$Old.WaitForExit(10000)) { throw 'Switchblade did not quit cleanly.' }
}
if (Get-Process -Name switchblade -ErrorAction SilentlyContinue) { return }

$start = [Diagnostics.ProcessStartInfo]::new($exe, '--background')
$start.WorkingDirectory = $folder
# Redirecting stdout and stderr still inherits other pipe handles from Git for Windows.
$start.UseShellExecute = $true
$start.WindowStyle = 'Hidden'
$setting = 'SWITCHBLADE_SNIPPET_PASTE'
$savedEnv = @{ $setting = [Environment]::GetEnvironmentVariable($setting) }
try {
    foreach ($item in Get-ChildItem Env:GIT_*) {
        $savedEnv[$item.Name] = $item.Value
        [Environment]::SetEnvironmentVariable($item.Name, $null)
    }
    [Environment]::SetEnvironmentVariable($setting, [Environment]::GetEnvironmentVariable($setting, 'User'))
    $active = [Diagnostics.Process]::Start($start)
} finally {
    foreach ($name in $savedEnv.Keys) {
        [Environment]::SetEnvironmentVariable($name, $savedEnv[$name])
    }
}
if (!$active) { throw "Windows did not start Switchblade $Version." }
for ($i = 0; $i -lt 20 -and !$active.HasExited; $i++) {
    Start-Sleep -Milliseconds 500
    if ((Get-ReleaseStatus).version -eq $Version -and !$active.HasExited) {
        Write-Host "Started Switchblade $Version (PID $($active.Id))."
        return
    }
}
if ($active.HasExited) { throw "Switchblade $Version exited during startup (exit $($active.ExitCode))." }
throw "Could not verify Switchblade $Version after startup."
