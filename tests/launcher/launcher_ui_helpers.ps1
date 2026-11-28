# Helpers shared by the launcher's UI harness scripts (dot-source this file): find a process's top-level
# window with UI Automation, read its text, press its buttons and photograph it. The photo is taken with
# PrintWindow, so another application's window on top (these tests run on a shared desktop) does not end up in it.

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes

Add-Type -Namespace R1DeltaTest -Name Native -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr hwnd, System.IntPtr hdc, uint flags);
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr hwnd, out RECT rect);
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential)]
public struct RECT { public int Left, Top, Right, Bottom; }
'@
[void][R1DeltaTest.Native]::SetProcessDPIAware()

$script:UiaElement = [System.Windows.Automation.AutomationElement]
$script:UiaScope = [System.Windows.Automation.TreeScope]

# Top-level windows of a process (title, UIA element), waiting up to $TimeoutSeconds for one whose title matches.
function Wait-ProcessWindow([int]$ProcessId, [string]$TitleLike, [int]$TimeoutSeconds = 60) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    $condition = [System.Windows.Automation.PropertyCondition]::new($script:UiaElement::ProcessIdProperty, $ProcessId)
    while ([DateTime]::UtcNow -lt $deadline) {
        $windows = [System.Windows.Automation.AutomationElement]::RootElement.FindAll($script:UiaScope::Children, $condition)
        for ($i = 0; $i -lt $windows.Count; $i++) {
            if ($windows[$i].Current.Name -like $TitleLike) { return $windows[$i] }
        }
        Start-Sleep -Milliseconds 200
    }
    return $null
}

# Every text a window shows (static text and edit boxes), joined by newlines.
function Get-WindowText($Window) {
    $text = [System.Collections.Generic.List[string]]::new()
    $all = $Window.FindAll($script:UiaScope::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
    for ($i = 0; $i -lt $all.Count; $i++) {
        $type = $all[$i].Current.ControlType
        if ($type -eq [System.Windows.Automation.ControlType]::Text -or $type -eq [System.Windows.Automation.ControlType]::Edit) {
            $name = $all[$i].Current.Name
            if ($name) { $text.Add($name) }
        }
    }
    return ($text -join "`n")
}

function Find-WindowButton($Window, [string]$Name) {
    $conditions = [System.Windows.Automation.AndCondition]::new(
        [System.Windows.Automation.PropertyCondition]::new($script:UiaElement::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button),
        [System.Windows.Automation.PropertyCondition]::new($script:UiaElement::NameProperty, $Name))
    return $Window.FindFirst($script:UiaScope::Descendants, $conditions)
}

function Invoke-WindowButton($Window, [string]$Name) {
    $button = Find-WindowButton $Window $Name
    if ($null -eq $button) { throw "No button '$Name' in window '$($Window.Current.Name)'" }
    ([System.Windows.Automation.InvokePattern]$button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)).Invoke()
}

# Saves a PNG of a window.
function Save-WindowImage($Window, [string]$Path) {
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    $handle = [IntPtr]$Window.Current.NativeWindowHandle
    $rect = New-Object R1DeltaTest.Native+RECT
    [void][R1DeltaTest.Native]::GetWindowRect($handle, [ref]$rect)
    $bitmap = [System.Drawing.Bitmap]::new($rect.Right - $rect.Left, $rect.Bottom - $rect.Top)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $deviceContext = $graphics.GetHdc()
    $PW_RENDERFULLCONTENT = 2
    [void][R1DeltaTest.Native]::PrintWindow($handle, $deviceContext, $PW_RENDERFULLCONTENT)
    $graphics.ReleaseHdc($deviceContext)
    $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $graphics.Dispose()
    $bitmap.Dispose()
    Write-Host "INFO: screenshot $Path"
}
