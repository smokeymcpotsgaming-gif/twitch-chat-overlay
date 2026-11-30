# Twitch Chat Overlay - window launcher with size/position memory.
# Opens overlay.html in a Chrome app window, tracks that window's bounds,
# and saves them when the window closes. Next run restores them exactly.
# (Launched by "Twitch Chat Overlay.bat" - double-click that, not this.)

Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;

public class TtoWin {
    [DllImport("user32.dll")]
    public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll")]
    public static extern bool IsWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")]
    public static extern bool SetWindowPos(IntPtr hWnd, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")]
    public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool IsIconic(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr hWnd, int cmd);

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    public static IntPtr FindByTitle(string prefix) {
        IntPtr result = IntPtr.Zero;
        EnumWindows(delegate(IntPtr hWnd, IntPtr lParam) {
            StringBuilder sb = new StringBuilder(512);
            GetWindowText(hWnd, sb, 512);
            string t = sb.ToString();
            if (t.StartsWith(prefix)) {
                if (t == prefix) { result = hWnd; return false; }
                if (result == IntPtr.Zero) result = hWnd;
            }
            return true;
        }, IntPtr.Zero);
        return result;
    }
}
"@

$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$stateFile = Join-Path $dir "window-size.txt"
$page = (Join-Path $dir "overlay.html") -replace '\\', '/'
$url = "file:///$page"

# ---- saved bounds (x, y, w, h) or defaults ----
$x = $null; $y = $null; $w = 440; $h = 920
if (Test-Path $stateFile) {
    $parts = ((Get-Content $stateFile -Raw).Trim()) -split ','
    if ($parts.Count -eq 4) {
        $tx = 0; $ty = 0; $tw = 0; $th = 0
        if ([int]::TryParse($parts[0], [ref]$tx) -and
            [int]::TryParse($parts[1], [ref]$ty) -and
            [int]::TryParse($parts[2], [ref]$tw) -and
            [int]::TryParse($parts[3], [ref]$th) -and
            $tw -ge 200 -and $th -ge 150) {
            $x = $tx; $y = $ty; $w = $tw; $h = $th
        }
    }
}

# if the saved position is no longer on any monitor, fall back to defaults
# (SM_XVIRTUALSCREEN=76, SM_YVIRTUALSCREEN=77, SM_CXVIRTUALSCREEN=78, SM_CYVIRTUALSCREEN=79)
$vl = [TtoWin]::GetSystemMetrics(76)
$vt = [TtoWin]::GetSystemMetrics(77)
$vw = [TtoWin]::GetSystemMetrics(78)
$vh = [TtoWin]::GetSystemMetrics(79)
if ($vw -gt 0 -and $vh -gt 0 -and $x -ne $null -and
    ($x -lt $vl - 50 -or $y -lt $vt - 50 -or
     $x -gt $vl + $vw - 100 -or $y -gt $vt + $vh - 100)) {
    $x = $null; $y = $null
}

# ---- single instance: focus the existing window instead of opening a copy ----
$existing = [TtoWin]::FindByTitle("Twitch Chat Overlay")
if ($existing -ne [IntPtr]::Zero) {
    if ([TtoWin]::IsIconic($existing)) { [void][TtoWin]::ShowWindow($existing, 9) }  # SW_RESTORE
    [void][TtoWin]::SetForegroundWindow($existing)
    exit
}

# ---- find Chrome ----
$chrome = @(
    "$env:ProgramFiles\Google\Chrome\Application\chrome.exe",
    "${env:ProgramFiles(x86)}\Google\Chrome\Application\chrome.exe",
    "$env:LocalAppData\Google\Chrome\Application\chrome.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1

if (-not $chrome) {
    $reg = Get-ItemProperty "HKCU:\Software\Microsoft\Windows\CurrentVersion\App Paths\chrome.exe" -ErrorAction SilentlyContinue
    if ($reg) { $chrome = $reg.'(Default)' }
}
if (-not $chrome) {
    Start-Process $page   # no Chrome found - default browser instead (no size memory)
    exit
}

# ---- launch: dedicated profile, so closing the window quits this Chrome
#      instance completely and never touches your normal browser ----
$profileDir = Join-Path $dir "tto-chrome-profile"
$launchArgs = @("--app=`"$url`"", "--window-size=$w,$h",
                "--user-data-dir=`"$profileDir`"", "--no-first-run",
                "--no-default-browser-check")
if ($x -ne $null) { $launchArgs += "--window-position=$x,$y" }
Start-Process $chrome -ArgumentList $launchArgs

# ---- wait for our window (title starts with "Twitch Chat Overlay") ----
$handle = [IntPtr]::Zero
for ($i = 0; $i -lt 150 -and $handle -eq [IntPtr]::Zero; $i++) {
    Start-Sleep -Milliseconds 100
    $handle = [TtoWin]::FindByTitle("Twitch Chat Overlay")
}
if ($handle -eq [IntPtr]::Zero) { exit }

# ---- restore and enforce bounds: Chrome may re-place the window during
#      startup (even seconds in), so keep correcting for a while ----
$flags = 0x0004                    # SWP_NOZORDER
$sx = 0; $sy = 0
if ($x -ne $null) {
    $sx = $x; $sy = $y
} else {
    $flags = $flags -bor 0x0002    # SWP_NOMOVE: only size, keep where Chrome put it
}
$enforceUntil = (Get-Date).AddSeconds(8)

# ---- track bounds while open; save when closed ----
$last = "0,0,$w,$h"
while ([TtoWin]::IsWindow($handle)) {
    $rect = New-Object TtoWin+RECT
    if ([TtoWin]::GetWindowRect($handle, [ref]$rect)) {
        $last = "$($rect.Left),$($rect.Top),$($rect.Right - $rect.Left),$($rect.Bottom - $rect.Top)"
        if ((Get-Date) -lt $enforceUntil) {
            $off = $false
            if ($x -ne $null) {
                $off = ($rect.Left -ne $x -or $rect.Top -ne $y -or
                        ($rect.Right - $rect.Left) -ne $w -or ($rect.Bottom - $rect.Top) -ne $h)
            } else {
                $off = (($rect.Right - $rect.Left) -ne $w -or ($rect.Bottom - $rect.Top) -ne $h)
            }
            if ($off) {
                [TtoWin]::SetWindowPos($handle, [IntPtr]::Zero, $sx, $sy, $w, $h, $flags) | Out-Null
            }
        }
    }
    Start-Sleep -Milliseconds 300
}
Set-Content -Path $stateFile -Value $last -Encoding ASCII

# ---- quit everything: give our Chrome instance a moment to exit on its own,
#      then clean up anything left from OUR dedicated profile only. Your own
#      Chrome (other profiles) is never touched. ----
for ($i = 0; $i -lt 10; $i++) {
    $leftover = @(Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" |
        Where-Object { $_.CommandLine -like "*tto-chrome-profile*" })
    if ($leftover.Count -eq 0) { break }
    Start-Sleep -Seconds 1
}
Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" |
    Where-Object { $_.CommandLine -like "*tto-chrome-profile*" } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
