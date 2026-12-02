param(
    [string]$BuildDir = (Join-Path $PSScriptRoot "..\build\release"),
    [int]$Port = 7777
)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$server = Join-Path $BuildDir "deadblizz_server.exe"
$client = Join-Path $BuildDir "deadblizz.exe"
$logs = Join-Path $root "perf-logs"
New-Item -ItemType Directory -Force -Path $logs | Out-Null
if (!(Test-Path $server) -or !(Test-Path $client)) {
    throw "Executables not found in $BuildDir. Pass the build directory as -BuildDir."
}
$scene = Join-Path $root "assets\scenes\test.dbscene"
$serverProcess = Start-Process -FilePath $server -ArgumentList @("--scene", $scene, "--port", "$Port") `
    -RedirectStandardOutput (Join-Path $logs "server.log") -RedirectStandardError (Join-Path $logs "server-error.log") -PassThru
Start-Sleep -Seconds 1
$clientA = Start-Process -FilePath $client -ArgumentList @("--connect", "127.0.0.1:$Port", "--name", "Perf-A", "--present-mode", "immediate") `
    -RedirectStandardOutput (Join-Path $logs "client-a.log") -RedirectStandardError (Join-Path $logs "client-a-error.log") -PassThru
$clientB = Start-Process -FilePath $client -ArgumentList @("--connect", "127.0.0.1:$Port", "--name", "Perf-B", "--present-mode", "immediate") `
    -RedirectStandardOutput (Join-Path $logs "client-b.log") -RedirectStandardError (Join-Path $logs "client-b-error.log") -PassThru
Write-Host "Started server PID $($serverProcess.Id) and client PIDs $($clientA.Id), $($clientB.Id)."
Write-Host "Logs: $logs. Close both client windows; then stop the server with: Stop-Process -Id $($serverProcess.Id)"
