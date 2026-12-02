param(
    [string]$BuildDir = "",
    [int]$Port = 7777
)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$logs = Join-Path $root "perf-logs"
if (Test-Path -LiteralPath $logs) {
    Get-ChildItem -LiteralPath $logs -Force | Remove-Item -Recurse -Force
} else {
    New-Item -ItemType Directory -Path $logs | Out-Null
}

if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $defaultCandidates = @(
        (Join-Path $root "build\release\Release"),
        (Join-Path $root "build\debug\Debug")
    )
    $BuildDir = $defaultCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Container } | Select-Object -First 1
    if ([string]::IsNullOrWhiteSpace($BuildDir)) {
        throw "No default build directory found. Checked: $($defaultCandidates -join ', '). Pass -BuildDir <path>."
    }
}

if (![System.IO.Path]::IsPathRooted($BuildDir)) {
    $BuildDir = Join-Path (Get-Location).Path $BuildDir
}
$BuildDir = [System.IO.Path]::GetFullPath($BuildDir)
$searchDirs = @(
    $BuildDir,
    (Join-Path $BuildDir "Release"),
    (Join-Path $BuildDir "Debug")
) | Select-Object -Unique
$checkedPaths = [System.Collections.Generic.List[string]]::new()
$server = $null
$client = $null
foreach ($directory in $searchDirs) {
    $candidateServer = Join-Path $directory "deadblizz_server.exe"
    $candidateClient = Join-Path $directory "deadblizz.exe"
    $checkedPaths.Add($candidateServer)
    $checkedPaths.Add($candidateClient)
    if ((Test-Path -LiteralPath $candidateServer -PathType Leaf) -and
        (Test-Path -LiteralPath $candidateClient -PathType Leaf)) {
        $server = $candidateServer
        $client = $candidateClient
        break
    }
}
if ($null -eq $server -or $null -eq $client) {
    throw "Could not find both deadblizz.exe and deadblizz_server.exe. Checked paths:`n - $($checkedPaths -join "`n - ")`nPass -BuildDir <path> to select another build."
}

$scene = Join-Path $root "assets\scenes\test.dbscene"
$serverProcess = $null
$clientA = $null
$clientB = $null
try {
    $serverProcess = Start-Process -FilePath $server -ArgumentList @("--scene", "`"$scene`"", "--port", "$Port") `
        -RedirectStandardOutput (Join-Path $logs "server.log") `
        -RedirectStandardError (Join-Path $logs "server-error.log") -PassThru
    Start-Sleep -Seconds 1
    if ($serverProcess.HasExited) {
        throw "Server exited during startup with code $($serverProcess.ExitCode). See $logs\server*.log."
    }

    $clientA = Start-Process -FilePath $client -ArgumentList @("--connect", "127.0.0.1:$Port", "--name", "Perf-A", "--present-mode", "immediate") `
        -RedirectStandardOutput (Join-Path $logs "client-a.log") `
        -RedirectStandardError (Join-Path $logs "client-a-error.log") -PassThru
    $clientB = Start-Process -FilePath $client -ArgumentList @("--connect", "127.0.0.1:$Port", "--name", "Perf-B", "--present-mode", "immediate") `
        -RedirectStandardOutput (Join-Path $logs "client-b.log") `
        -RedirectStandardError (Join-Path $logs "client-b-error.log") -PassThru

    Write-Host "Started server PID $($serverProcess.Id) and client PIDs $($clientA.Id), $($clientB.Id)."
    Write-Host "Close both client windows; the server will stop automatically. Logs: $logs"
    Wait-Process -Id @($clientA.Id, $clientB.Id)
}
finally {
    foreach ($clientProcess in @($clientA, $clientB)) {
        if ($null -ne $clientProcess -and !$clientProcess.HasExited) {
            Stop-Process -Id $clientProcess.Id -Force -ErrorAction SilentlyContinue
        }
    }
    if ($null -ne $serverProcess -and !$serverProcess.HasExited) {
        Stop-Process -Id $serverProcess.Id -Force -ErrorAction SilentlyContinue
        Wait-Process -Id $serverProcess.Id -ErrorAction SilentlyContinue
    }

    foreach ($clientLog in @("client-a.log", "client-b.log")) {
        $path = Join-Path $logs $clientLog
        Write-Host "`n--- Last 25 Performance FPS lines: $clientLog ---"
        if (Test-Path -LiteralPath $path) {
            $matches = Get-Content -LiteralPath $path | Select-String -Pattern "Performance FPS" | Select-Object -Last 25
            if ($matches) {
                $matches | ForEach-Object { Write-Host $_.Line }
            } else {
                Write-Host "No Performance FPS lines found."
            }
        } else {
            Write-Host "Log file was not created."
        }
    }
}
