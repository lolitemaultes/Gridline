# Gridline - K-475 A7c: the screen-reader bridge on Windows, read and driven through UI Automation (the API Narrator
# and NVDA use), in CI. Starts gridline-app (shown: UI Automation lists only shown windows) with an isolated config
# folder, then:
#  * finds the app's window (by its process: the title is the song's) and, under it, the transport's "Play / pause" button;
#  * presses it with the Invoke pattern;
#  * finds the master volume ("Volume"), reads its range value (0.8 in 0..1.25), sets it to 1.0 and reads 1.0 back,
#    then steps it up and down by its SmallChange (UI Automation has no increment call: readers step with SetValue);
#  * moves keyboard focus to the Metronome and reads it back as UI Automation's focused element;
#  * quits the app through its live dev input (quit discard).
#   powershell -File tools/ci/a11y-smoke-windows.ps1 <gridline-app.exe> <song> <work dir>
# When there is no window or no button it says why: whether the app still runs, its exit code, its output, its log and
# the windows on the desktop. Exit code 0 when every check passed. Unverified until it has run on a GitHub runner (continue-on-error there).
param([string]$App, [string]$Song, [string]$Work)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$failures = 0
function Check($cond, $msg) {
  if ($cond) { Write-Host "ok - $msg" } else { Write-Host "FAIL: $msg"; $script:failures++ }
}

Remove-Item -Recurse -Force $Work -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$Work/cfg/gridline" | Out-Null
'{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}' | Set-Content -Encoding ascii "$Work/cfg/gridline/settings.json"
Copy-Item $Song "$Work/song.gridline.json"
$live = Join-Path $Work "live.txt"
$env:GRIDLINE_CONFIG_HOME = "$Work/cfg"
$env:SDL_AUDIODRIVER = "dummy"
$env:GRIDLINE_NO_PLUGIN_SCAN = "1"
$env:GRIDLINE_HIDE_PLUGINS = "all"
$proc = Start-Process -FilePath $App -ArgumentList @("$Work/song.gridline.json", "--no-ui-sounds", "--no-update-check", "--size", "1440x900",
  "--layout", "studio", "--dev-input-live", $live) -PassThru -RedirectStandardOutput "$Work/out.txt" -RedirectStandardError "$Work/err.txt"
$null = $proc.Handle  # (kept open: without it PowerShell does not know the exit code later)

function Find($root, $name, $scope) {
  $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  return $root.FindFirst($scope, $cond)
}
function Wait-Find($root, $name, $scope, $seconds) {
  $end = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $end) {
    $e = Find $root $name $scope
    if ($e) { return $e }
    Start-Sleep -Milliseconds 500
  }
  return $null
}
# The app's windows on the desktop, whatever they are called: the loading window, then the main one with the song's name.
function App-Windows($desktop) {
  $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  return @($desktop.FindAll([System.Windows.Automation.TreeScope]::Children, $cond))
}
# Why there is nothing to read. Never fails itself.
function Explain($desktop) {
  try {
    $proc.Refresh()
    if ($proc.HasExited) { Write-Host "  the app has ended, exit code $($proc.ExitCode)" } else { Write-Host "  the app still runs (process $($proc.Id))" }
    Write-Host "  windows on the desktop:"
    foreach ($w in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition)) {
      try { Write-Host "    '$($w.Current.Name)' class $($w.Current.ClassName) process $($w.Current.ProcessId)" } catch { Write-Host "    (a window that went away)" }
    }
  } catch { Write-Host "  (no more about the process or the desktop: $_)" }
  $files = @("$Work/out.txt", "$Work/err.txt")
  $files += @(Get-ChildItem -Recurse -File "$Work/cfg" -Include *.log -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
  foreach ($f in $files) {
    Write-Host "  --- $f"
    Get-Content $f -Tail 60 -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "    $_" }
  }
}

try {
  $desktop = [System.Windows.Automation.AutomationElement]::RootElement
  $win = $null
  $play = $null
  $seen = $false
  $end = (Get-Date).AddSeconds(180)
  while (-not $play -and (Get-Date) -lt $end -and -not $proc.HasExited) {
    foreach ($w in (App-Windows $desktop)) {
      $seen = $true
      try { $play = Find $w "Play / pause" ([System.Windows.Automation.TreeScope]::Descendants) } catch { $play = $null }  # (the loading window goes away meanwhile)
      if ($play) { $win = $w; break }
    }
    if (-not $play) { Start-Sleep -Milliseconds 500 }
  }
  Check $seen "a window of the app"
  if (-not $play) { Explain $desktop }
  if (-not $win) {
    Check $false "the transport's Play / pause button"
  } else {
    Write-Host "  (the window is named '$($win.Current.Name)')"
    Check ($play -ne $null) "the transport's Play / pause button"
    if ($play) {
      Check ($play.Current.ControlType -eq [System.Windows.Automation.ControlType]::Button) "it is a button ($($play.Current.ControlType.ProgrammaticName))"
      $inv = $play.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)
      $inv.Invoke()
      Check $true "pressed through the Invoke pattern"
    }
    $vol = Wait-Find $win "Volume" ([System.Windows.Automation.TreeScope]::Descendants) 30
    Check ($vol -ne $null) "the master volume, named Volume"
    if ($vol) {
      $rv = $vol.GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern)
      $v0 = $rv.Current.Value
      Check ([math]::Abs($v0 - 0.8) -lt 1e-6 -and $rv.Current.Maximum -eq 1.25) "its value and range: $v0 in $($rv.Current.Minimum)..$($rv.Current.Maximum)"
      $rv.SetValue(1.0)
      $end = (Get-Date).AddSeconds(10)
      while ((Get-Date) -lt $end -and [math]::Abs($rv.Current.Value - 1.0) -gt 1e-6) { Start-Sleep -Milliseconds 300 }
      Check ([math]::Abs($rv.Current.Value - 1.0) -lt 1e-6) "set to 1.0 and read back ($($rv.Current.Value))"
      # a step as Narrator and NVDA make it: UI Automation has no increment call, so SetValue(value +/- SmallChange)
      $step = $rv.Current.SmallChange
      Check ($step -gt 0) "it offers a step, SmallChange ($step)"
      if ($step -gt 0) {
        $from = $rv.Current.Value
        $rv.SetValue($from + $step)
        $end = (Get-Date).AddSeconds(10)
        while ((Get-Date) -lt $end -and [math]::Abs($rv.Current.Value - ($from + $step)) -gt 1e-6) { Start-Sleep -Milliseconds 300 }
        Check ([math]::Abs($rv.Current.Value - ($from + $step)) -lt 1e-6) "one step up ($from to $($rv.Current.Value))"
        $rv.SetValue($from)
        $end = (Get-Date).AddSeconds(10)
        while ((Get-Date) -lt $end -and [math]::Abs($rv.Current.Value - $from) -gt 1e-6) { Start-Sleep -Milliseconds 300 }
        Check ([math]::Abs($rv.Current.Value - $from) -lt 1e-6) "and one step down ($($rv.Current.Value))"
      }
    }
    $met = Wait-Find $win "Metronome" ([System.Windows.Automation.TreeScope]::Descendants) 30
    if ($met) {
      $met.SetFocus()
      $end = (Get-Date).AddSeconds(10)
      $f = $null
      while ((Get-Date) -lt $end) {
        $f = [System.Windows.Automation.AutomationElement]::FocusedElement
        if ($f -and $f.Current.Name -eq "Metronome") { break }
        Start-Sleep -Milliseconds 300
      }
      Check ($f -and $f.Current.Name -eq "Metronome") "keyboard focus moved to the Metronome ($($f.Current.Name))"
    } else {
      Check $false "the Metronome"
    }
  }
} finally {
  "0 quit discard" | Set-Content -Encoding ascii $live
  if (-not $proc.WaitForExit(30000)) { $proc.Kill(); Check $false "the app quit (it had to be stopped)" }
}
if ($failures -gt 0) { Write-Host "FAILED: $failures"; exit 1 }
Write-Host "all passed"
exit 0
