param(
    [string]$ProcessName = "EmuHawk",
    [string]$OutBase = "build/emu_window",
    [switch]$BringToFront
)

Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public class WinCap {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBlt, uint nFlags);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT lpRect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT lpPoint);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
}
"@

$p = Get-Process -Name $ProcessName -ErrorAction SilentlyContinue |
    Where-Object { $_.MainWindowHandle -ne 0 } |
    Select-Object -First 1
if (-not $p) {
    Write-Output "NO-PROCESS"
    exit 1
}

$h = $p.MainWindowHandle
$r = New-Object WinCap+RECT
[void][WinCap]::GetClientRect($h, [ref]$r)
$w = $r.Right - $r.Left
$hh = $r.Bottom - $r.Top
if ($w -le 0 -or $hh -le 0) {
    Write-Output "BAD-RECT ${w}x${hh}"
    exit 1
}

$dir = Split-Path -Parent $OutBase
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }

$size = New-Object System.Drawing.Size($w, $hh)
$pw = New-Object System.Drawing.Bitmap($w, $hh)
$g = [System.Drawing.Graphics]::FromImage($pw)
$hdc = $g.GetHdc()
$ok = [WinCap]::PrintWindow($h, $hdc, 2)
$g.ReleaseHdc($hdc)
$g.Dispose()
$pw.Save("${OutBase}_printwindow.png", [System.Drawing.Imaging.ImageFormat]::Png)
$pw.Dispose()

if ($BringToFront) {
    [void][WinCap]::ShowWindow($h, 9)
    [void][WinCap]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0043)
    [void][WinCap]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 1200
}

$pt = New-Object WinCap+POINT
$pt.X = 0
$pt.Y = 0
[void][WinCap]::ClientToScreen($h, [ref]$pt)
$scr = New-Object System.Drawing.Bitmap($w, $hh)
$g2 = [System.Drawing.Graphics]::FromImage($scr)
$g2.CopyFromScreen($pt.X, $pt.Y, 0, 0, $size)
$g2.Dispose()
$scr.Save("${OutBase}_screen.png", [System.Drawing.Imaging.ImageFormat]::Png)
$scr.Dispose()

if ($BringToFront) {
    [void][WinCap]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x0043)
}

Write-Output "CAPTURE ok=$ok size=${w}x${hh} pid=$($p.Id) hwnd=$h"
