#requires -Version 7.3
[CmdletBinding(DefaultParameterSetName='Release')]
param(
    [Parameter(ParameterSetName='Release')][switch]$Release,
    [Parameter(ParameterSetName='Deploy', Mandatory)][switch]$Deploy,
    [Parameter(ParameterSetName='Deploy')][ValidatePattern('^[0-9a-f]{40}$')][string]$Commit,
    [Parameter(ParameterSetName='Install', Mandatory)][switch]$InstallHook
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
function Install-PushHook {
    $hooks = git config --get --default '' core.hooksPath
    if ($hooks) { throw 'A custom hooks directory is configured. Preserve it and chain scripts/reference-transaction manually.' }
    $hook = git rev-parse --git-path hooks/reference-transaction
    if ((Test-Path -LiteralPath $hook) -and !(Select-String -LiteralPath $hook -SimpleMatch 'Installed locally by build.ps1 -InstallHook.' -Quiet)) {
        throw "Preserved the existing $hook hook."
    }
    Copy-Item -LiteralPath scripts/reference-transaction -Destination $hook
    Write-Host "Installed $hook"
}

function Build-PortableRelease($source, $output) {
    $queue = Join-Path $HOME 'repos\Agents.Config\jobs\jobs.py'
    $bash = Join-Path $env:ProgramFiles 'Git\bin\bash.exe'
    git archive --format=tar "--output=$source.tar" $Commit
    # Git's tar interprets the drive letter as a remote host inside hooks.
    & "$env:SystemRoot\System32\tar.exe" -xf "$source.tar" -C $source
    $pin = Select-String -Path "$source\scripts\toolchain.sh" -Pattern '^BLOOD_TAG="([^"]+)"'
    $compiler = $pin.Matches[0].Groups[1].Value
    $blood = Join-Path $PSScriptRoot ".toolchain\$compiler\bin\blood.exe"
    if (Test-Path -LiteralPath $blood -PathType Leaf) {
        $hash = Select-String -Path "$source\scripts\toolchain.sh" -Pattern '^BLOOD_WINDOWS_SHA256="([a-f0-9]{64})"'
        if ((Get-FileHash -LiteralPath $blood -Algorithm SHA256).Hash -ne $hash.Matches[0].Groups[1].Value) {
            throw "Blood $compiler doesn't match the pinned Windows checksum."
        }
    } else {
        $blood = (Get-Content -Raw "$HOME\.agents\skill-library\blood-tools.json" | ConvertFrom-Json).blood
    }
    if (!((& $blood --version) -like "blood $compiler *")) { throw "Expected Blood $compiler" }

    $env:SWITCHBLADE_VERSION = $version
    $env:SWITCHBLADE_BUILD_CHANNEL = 'local'
    $env:SWITCHBLADE_BLOOD = $blood.Replace('\','/')
    $env:SWITCHBLADE_HOME = "$source\.profile"
    $env:BLOOD_TOOLCHAIN = 'local'
    $env:BLOOD_CACHE_DIR = "$env:TEMP\switchblade-fork-cache"
    $env:BLOOD_DB = $null
    $env:BLOOD_STD_STORE = $null

    Push-Location -LiteralPath $source
    try {
        py -3 $queue run build --label "Switchblade $version" --wait 0 -- $bash scripts/build-windows.sh --release -o "$output\switchblade.exe" 2>&1 | Out-Host
        Copy-Item LICENSE $output
        Copy-Item libs/bwasm/LICENSE "$output\LICENSE.bwasm"
        foreach ($name in 'switchblade.exe','switchblade.com','vcruntime140.dll','icons\vamp.png') {
            if (!(Test-Path -LiteralPath "$output\$name" -PathType Leaf)) { throw "Missing $name" }
        }
        $cli = "$output\switchblade.com"
        if ((& $cli --version) -ne "switchblade $version (local)") { throw 'Unexpected version' }
        $results = (& $cli ctl search 'import raycast' | ConvertFrom-Json).data
        if ($results.key -notcontains 'cmd:import_launcher') { throw 'Missing Windows import command' }
        Set-Content -LiteralPath "$output\commit.txt" -Value $Commit -Encoding ascii
    } finally {
        Pop-Location
    }
}

function Publish-PortableRelease($output, $backup) {
    if ((git rev-parse $tracking) -ne $Commit) { throw 'A newer push superseded this release.' }
    if (!(Test-Path -LiteralPath (Split-Path $target))) { throw 'Dropbox Programs folder not found.' }
    if (!(Test-Path -LiteralPath $target)) {
        [IO.Directory]::Move($output, $target)
        return
    }
    if (!(Test-Path -LiteralPath "$target\commit.txt")) {
        throw "Preserved unmanaged folder $target"
    }

    # Renaming an in-use executable on the same volume keeps the old process
    # running. Replace it last, after all of its supporting files are ready.
    $changed = [Collections.Generic.Stack[string]]::new()
    try {
        $files = Get-ChildItem -LiteralPath $output -File -Recurse | Sort-Object { $_.Name -eq 'switchblade.exe' }
        foreach ($file in $files) {
            $name = [IO.Path]::GetRelativePath($output, $file.FullName)
            $dest = Join-Path $target $name
            $old = Join-Path $backup $name
            $null = [IO.Directory]::CreateDirectory((Split-Path $dest))
            if (Test-Path -LiteralPath $dest) {
                if ((Get-FileHash -LiteralPath $dest).Hash -eq (Get-FileHash -LiteralPath $file.FullName).Hash) { continue }
                $null = [IO.Directory]::CreateDirectory((Split-Path $old))
                [IO.File]::Move($dest, $old)
            }
            $changed.Push($name)
            [IO.File]::Move($file.FullName, $dest)
        }
        if ((& "$target\switchblade.com" --version) -ne "switchblade $version (local)") {
            throw 'Deployed version did not match.'
        }
    } catch {
        foreach ($name in $changed) {
            if (!(Test-Path -LiteralPath "$output\$name")) { [IO.File]::Move("$target\$name", "$output\$name") }
            if (Test-Path -LiteralPath "$backup\$name") { [IO.File]::Move("$backup\$name", "$target\$name") }
        }
        throw
    }
}

function Wait-DeployLock {
    $path = Join-Path (git rev-parse --path-format=absolute --git-common-dir) 'switchblade-deploy.lock'
    while ($true) {
        try { return [IO.File]::Open($path, 'OpenOrCreate', 'Write', 'None') }
        catch [IO.IOException] {
            if (($_.Exception.HResult -band 0xffff) -notin 32,33) { throw }
            Start-Sleep -Seconds 1
        }
    }
}

function Remove-BuildFolder($path) {
    if ((Split-Path $path) -ne $work -or (Split-Path $path -Leaf) -notmatch '^(source|release|previous)-[0-9a-f-]{36}$') {
        throw "Unexpected build path $path"
    }
    Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction SilentlyContinue
}

$tracking = 'refs/remotes/origin/windows-snippets'
$work = Join-Path $PSScriptRoot '.build'
$target = Join-Path $HOME 'Dropbox\Windows\Programs\Switchblade'
$source = Join-Path $work "source-$([guid]::NewGuid())"
$output = Join-Path $work "release-$([guid]::NewGuid())"
$backup = Join-Path $work "previous-$([guid]::NewGuid())"
$saved = @{}
foreach ($key in 'SWITCHBLADE_VERSION','SWITCHBLADE_BUILD_CHANNEL','SWITCHBLADE_BLOOD','SWITCHBLADE_HOME','SWITCHBLADE_CONTROL_SOCK',
                 'BLOOD_TOOLCHAIN','BLOOD_CACHE_DIR','BLOOD_DB','BLOOD_STD_STORE') {
    $saved[$key] = [Environment]::GetEnvironmentVariable($key)
}

$lock = $null
$logging = $false
Push-Location -LiteralPath $PSScriptRoot
try {
    if ($InstallHook) { Install-PushHook; return }
    $lock = Wait-DeployLock
    # An up-to-date push also writes the remote tracking ref. A manual
    # -Deploy without a hook commit always rebuilds, including repairs.
    if ($Deploy -and $Commit -and (Test-Path -LiteralPath "$target\commit.txt") -and
        (Get-Content -LiteralPath "$target\commit.txt" -Raw).Trim() -eq $Commit -and
        (Test-Path -LiteralPath "$target\switchblade.exe") -and (Test-Path -LiteralPath "$target\switchblade.com")) {
        Write-Host "Switchblade is already deployed at $Commit."
        return
    }
    $null = [IO.Directory]::CreateDirectory($work)
    Start-Transcript -Path "$work\deploy.log" -Force | Out-Null
    $logging = $true
    if (!$Commit) { $Commit = git rev-parse HEAD }
    if ($Deploy -and (git rev-parse $tracking) -ne $Commit) {
        throw 'Deploy only the current pushed windows-snippets commit.'
    }

    $tag = git describe --tags --abbrev=0 --match 'v[0-9]*' $Commit
    if ($tag -notmatch '^v(\d+\.\d+\.\d+)$') { throw "Unexpected release tag $tag" }
    $version = "$($Matches[1])-fork.$($Commit.Substring(0, 9))"
    Write-Host "Building $version from $Commit"
    $null = [IO.Directory]::CreateDirectory($source)
    $null = [IO.Directory]::CreateDirectory($output)
    Build-PortableRelease $source $output
    if ($Deploy) {
        foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key, $saved[$key]) }
        $instances = @(Get-Process -Name switchblade -ErrorAction SilentlyContinue)
        $running = $instances.Count -eq 1 -and $instances[0].Path -eq "$target\switchblade.exe"
        Publish-PortableRelease $output $backup
        Remove-BuildFolder $output
        Write-Host "Deployed $version to $target."
        if ($instances.Count -eq 0) {
            & "$source\scripts\restart-windows.ps1" -Version $version
        } elseif ($running -and (Test-Path -LiteralPath "$backup\switchblade.exe")) {
            & "$source\scripts\restart-windows.ps1" -Old $instances[0] -Version $version
        }
        Remove-BuildFolder $backup
    } else {
        Write-Host "Release ready in $output"
    }
} catch {
    Write-Host "Switchblade release failed: $_" -ForegroundColor Red
    throw
} finally {
    foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key, $saved[$key]) }
    Pop-Location
    if ($lock) {
        Remove-BuildFolder $source
        Remove-Item -LiteralPath "$source.tar" -Force -ErrorAction SilentlyContinue
        if ($logging) { Stop-Transcript | Out-Null }
        $lock.Dispose()
    }
}
