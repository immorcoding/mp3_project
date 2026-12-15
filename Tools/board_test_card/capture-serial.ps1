# Board serial log capture: append each line with a timestamp until stopped.
# The log file stays readable while written, so it can be tailed during capture.
# ANSI colour codes from the firmware logger are always stripped before writing.
param(
    [Parameter(Mandatory)][string]$Port,
    [Parameter(Mandatory)][string]$OutFile,
    [int]$Baud = 115200
)

# .NET resolves relative paths against the process directory, not the PowerShell location.
$OutFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutFile)
$stream = [System.IO.File]::Open($OutFile,
    [System.IO.FileMode]::Append,
    [System.IO.FileAccess]::Write,
    [System.IO.FileShare]::ReadWrite)
$writer = New-Object System.IO.StreamWriter($stream, (New-Object System.Text.UTF8Encoding($false)))
$writer.AutoFlush = $true

$serial = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$serial.Encoding = [System.Text.Encoding]::UTF8
$serial.DtrEnable = $true
$serial.ReadTimeout = 500
$serial.NewLine = "`n"

# ESC [ <params> <letter>: the logger's colour codes (e.g. ESC[32m, ESC[0m).
$ansiPattern = [regex]'\x1b\[[0-9;?]*[A-Za-z]'

# The CDC port disappears on reset or re-enumeration; retry opening every second.
while ($true) {
    try {
        if (-not $serial.IsOpen) { $serial.Open() }
        $line = $ansiPattern.Replace($serial.ReadLine().TrimEnd("`r"), '')
        $stamp = (Get-Date).ToString('HH:mm:ss.fff')
        $writer.WriteLine("$stamp $line")
    }
    catch [System.TimeoutException] { }
    catch {
        if ($serial.IsOpen) { try { $serial.Close() } catch { } }
        Start-Sleep -Seconds 1
    }
}
