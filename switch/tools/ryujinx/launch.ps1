# Launch the Switch build with a private Ryujinx profile.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Global','JP')][string]$Edition,
    [Parameter(Mandatory)][string]$Root,
    [Parameter(Mandatory)][string]$Executable,
    [string]$Runtime,
    [string]$BrowserPython = 'python.exe',
    [string]$BrowserScript = (Join-Path $PSScriptRoot '../bunker_view.py'),
    [switch]$Pin7800X3D
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path -LiteralPath $Root).Path
$Executable = (Resolve-Path -LiteralPath $Executable).Path
$data = Join-Path $Root 'ryujinx-data'
$game = Join-Path $data "sdcard\switch\Bunker$Edition"
$nro = Join-Path $game "Bunker$Edition.nro"
if (!(Test-Path -LiteralPath "$data\Config.json" -PathType Leaf) -or
    !(Test-Path -LiteralPath $nro -PathType Leaf)) {
    throw "Expected an isolated ryujinx-data\Config.json and $nro."
}
if (!(Test-Path -LiteralPath "$game\revision\0\list.bin") -and
    !(Test-Path -LiteralPath "$game\revisions\0\list.bin") -and
    !(Test-Path -LiteralPath "$game\0\list.bin")) {
    throw "Extract this edition's assets into $game\revision\0."
}
if ($Runtime) {
    $env:DOTNET_ROOT_X64 = (Resolve-Path -LiteralPath $Runtime).Path
    $env:DOTNET_ROOT = $env:DOTNET_ROOT_X64
}
$env:NX_EXIT_ON_GUEST_END = '1'
$env:NX_PROFILE_ROOT = "$Root\cache\$Edition\cpu"
$env:NX_SHADER_DIRECTORY = "$Root\cache\$Edition\graphics"
$null = New-Item -ItemType Directory -Force $env:NX_PROFILE_ROOT, $env:NX_SHADER_DIRECTORY
# Direct dispatch avoids queuing the game's many small buffer updates on another thread.
$flags = @('--no-gui','--backend-threading','Off','--audio-volume','0','--enable-keyboard','--disable-warning-logs','--disable-stub-logs',
    '--disable-file-logging','--lan-interface-id','0','--vsync-mode','Unbounded',
    '--profile','Ryujinx','--ignore-controller-applet','--root-data-dir',
    ('"{0}"' -f $data),('"{0}"' -f $nro))

function Set-GuestThreadPlacement([System.Diagnostics.Process]$App, [long]$Offset) {
    # The masks below are for one eight-core 7800X3D with SMT.
    $cpu = Get-ItemPropertyValue -LiteralPath 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0' -Name ProcessorNameString
    if ($cpu -notmatch '7800X3D' -or $App.ProcessorAffinity.ToInt64() -ne 65535) { return }
    $log = Join-Path $game 'debug.log'
    $start = $App.StartTime.ToUniversalTime()
    # Initial installation can include the entire shader library.
    $limit = $start.AddHours(1)
    # Each NRO appends to debug.log. Read this process's section only.
    $lines = $null
    while (!$App.HasExited -and [DateTime]::UtcNow -lt $limit) {
        Start-Sleep -Milliseconds 750
        if (!(Test-Path -LiteralPath $log -PathType Leaf)) { continue }
        $file = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite')
        try {
            if ($file.Length -lt $Offset) { $Offset = 0 }
            if ($file.Length -eq $Offset) { continue }
            $file.Position = $Offset
            $reader = [IO.StreamReader]::new($file)
            try { $lines = $reader.ReadToEnd() }
            finally { $reader.Dispose() }
        } finally { $file.Dispose() }
        if ($lines.Contains('[boot] frame 120 rendered')) { break }
    }
    if ($App.HasExited -or [DateTime]::UtcNow -ge $limit) { return }
    if (!('BunkerGuestThreads' -as [type])) {
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class BunkerGuestThreads {
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint id);
    [DllImport("kernel32.dll")] static extern int GetThreadDescription(IntPtr thread, out IntPtr name);
    [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr ptr);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    public static string Description(uint id) {
        var handle = OpenThread(0x0800, false, id);
        if (handle == IntPtr.Zero) return "";
        try {
            if (GetThreadDescription(handle, out var ptr) < 0) return "";
            try { return Marshal.PtrToStringUni(ptr) ?? ""; }
            finally { LocalFree(ptr); }
        } finally { CloseHandle(handle); }
    }
}
"@
    }
    $roles = @{'GPU.MainThread' = 8; 'GUI.RenderThread' = 6; 'GUI.RenderLoop' = 6; 'HLE.TimeManager' = 4}
    $cores = @{'UnityMain' = 14; 'UnityGfxDeviceWorker' = 10; 'Job.Worker 0' = 12; 'Job.Worker 1' = 2}
    foreach ($match in $lines -split "\r?\n" | Select-String -Pattern '^\[thread\] (\d+) (UnityMain|UnityGfxDeviceWorker|Job.Worker [01])$') {
        $parts = $match.Matches[0].Groups
        $roles['HLE.GuestThread.' + $parts[1].Value] = $cores[$parts[2].Value]
    }
    if (!$roles.ContainsValue(14) -or !$roles.ContainsValue(10)) {
        Write-Warning 'Continuing without thread placement. Missing Unity thread names.'
        return
    }
    $App.Refresh()
    $App.PriorityClass = 'High'
    $assigned = 0
    foreach ($thread in $App.Threads) {
        $role = [BunkerGuestThreads]::Description($thread.Id)
        if (!$roles.ContainsKey($role)) { continue }
        $thread.ProcessorAffinity = [IntPtr](1 -shl $roles[$role])
        $thread.PriorityLevel = if ($role -like 'HLE.GuestThread.*') { 'Highest' }
                               elseif ($role -eq 'HLE.TimeManager') { 'Normal' }
                               else { 'AboveNormal' }
        ++$assigned
    }
    Write-Output "Assigned $assigned emulator threads to separate cores."
}

# Keep one process per data directory. Reopening an active profile could
# race both the game save and the emulator's configuration updates.
$BrowserPython = (Get-Command $BrowserPython -CommandType Application -ErrorAction Stop | Select-Object -First 1).Path
$BrowserScript = (Resolve-Path -LiteralPath $BrowserScript).Path
$session = Join-Path $game 'bunker-site.json'
$endpoint = Join-Path $game 'bunker-view.txt'
$stop = Join-Path $Root "$Edition-browser.stop"
$bridge = $null
$guard = [IO.File]::Open((Join-Path $Root 'running.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
try {
    # Only these ephemeral endpoints belong to the standalone browser host.
    foreach ($path in @($session, $endpoint, $stop)) {
        if (Test-Path -LiteralPath $path -PathType Leaf) { Remove-Item -LiteralPath $path }
    }
    $viewArgs = @('-X','utf8','-u',('"{0}"' -f $BrowserScript),'--sd',('"{0}"' -f $game),
                  '--resident','--port','0','--stop',('"{0}"' -f $stop))
    $bridge = Start-Process -FilePath $BrowserPython -ArgumentList $viewArgs -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput "$Root\$Edition-browser.log" -RedirectStandardError "$Root\$Edition-browser-error.log"
    $previous = Get-Item -LiteralPath "$game\debug.log" -ErrorAction SilentlyContinue
    $offset = if ($previous) { $previous.Length } else { 0 }
    $window = if ($env:NX_OFFSCREEN -eq '1') { 'Hidden' } else { 'Normal' }
    # Keep playback timing while the headless emulator has no sound output.
    # The calling shell and other SDL applications keep their audio settings.
    $audioDriver = $env:SDL_AUDIO_DRIVER
    try {
        $env:SDL_AUDIO_DRIVER = 'dummy'
        $app = Start-Process -FilePath $Executable -WorkingDirectory (Split-Path $Executable) -ArgumentList $flags `
            -WindowStyle $window -PassThru -RedirectStandardOutput "$Root\$Edition.log" `
            -RedirectStandardError "$Root\$Edition-error.log"
    } finally {
        $env:SDL_AUDIO_DRIVER = $audioDriver
    }
    Write-Output "Launched $Edition with process ID $($app.Id)"
    if ($Pin7800X3D) {
        try { Set-GuestThreadPlacement $app $offset }
        catch { Write-Warning "Continuing with normal scheduling. $_" }
    }
    if ($bridge.HasExited) { Write-Warning "Check $Root\$Edition-browser-error.log. The Bunker browser exited." }
    $app.WaitForExit()
    if ($app.ExitCode) {
        throw "Ryujinx exited with code $($app.ExitCode). See $Root\$Edition-error.log and $game\debug.log."
    }
} finally {
    try {
        if ($bridge -and !$bridge.HasExited) {
            [IO.File]::WriteAllText($stop, 'stop')
            if (!$bridge.WaitForExit(20000)) { $bridge.Kill($true) }
        }
        foreach ($path in @($session, $endpoint, $stop)) {
            if (Test-Path -LiteralPath $path -PathType Leaf) { Remove-Item -LiteralPath $path }
        }
    } finally { $guard.Dispose() }
}
