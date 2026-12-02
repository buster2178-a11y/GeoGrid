# Launches Project64 with the ROM, then reports whether it stays alive and what
# windows/dialogs it shows. Used to diagnose "ROM broken" reports from P64.
$exe = "C:\Program Files (x86)\Project64 3.0\Project64.exe"
$rom = "C:\Users\buster2178\Desktop\AI Work Place\N64 Geo SDK\geogrid.z64"

Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class Win {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
}
"@

$p = Start-Process -FilePath $exe -ArgumentList "`"$rom`"" -PassThru
Start-Sleep -Seconds 12
$p.Refresh()
if ($p.HasExited) {
    "RESULT: Project64 exited, code=$($p.ExitCode)"
} else {
    "RESULT: Project64 running, main title=[$($p.MainWindowTitle)]"
}

$found = New-Object System.Collections.ArrayList

$cb = [Win+EnumProc]{
    param($h, $l)
    $wpid = 0
    [Win]::GetWindowThreadProcessId($h, [ref]$wpid) | Out-Null
    if ($wpid -eq $p.Id -and [Win]::IsWindowVisible($h)) {
        $sb = New-Object System.Text.StringBuilder 512
        [Win]::GetWindowText($h, $sb, 512) | Out-Null

        $cb2 = [Win+EnumProc]{
            param($ch, $l2)
            $s2 = New-Object System.Text.StringBuilder 512
            [Win]::GetWindowText($ch, $s2, 512) | Out-Null
            if ($s2.ToString().Trim()) { [void]$found.Add("  child: " + $s2.ToString()) }
            return $true
        }
        [Win]::EnumChildWindows($h, $cb2, [IntPtr]::Zero) | Out-Null

        [void]$found.Add("window: [" + $sb.ToString() + "]")
    }
    return $true
}
[Win]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null
$found | Select-Object -First 40

if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
