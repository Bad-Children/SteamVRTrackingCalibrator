[CmdletBinding()]
param(
    [int]$SteamVrWaitSeconds = 3,
    [int]$PicoRegistrationWaitSeconds = 10,
    [switch]$UseShellLaunch,
    [switch]$NoOverlay
)
$ErrorActionPreference = 'Stop'
$appRoot = $PSScriptRoot
$proxyDir = Join-Path $appRoot 'pico_proxy_driver'
$dataDir = Join-Path $appRoot 'data'
$picoPathFile = Join-Path $dataDir 'pico_path.txt'
if (-not (Test-Path -LiteralPath $picoPathFile -PathType Leaf)) { throw '本运行版尚未安装。请先运行 install.cmd 选择 PICO Connect。' }
$picoRoot = (Get-Content -Raw -Encoding UTF8 -LiteralPath $picoPathFile).Trim()
if (-not (Test-Path -LiteralPath (Join-Path $proxyDir 'resources')) -or -not (Test-Path -LiteralPath (Join-Path $proxyDir 'bin\win64\driver_pico_original.dll'))) {
    throw '本运行版缺少 PICO 后端链接，请重新运行 install.cmd。'
}
$picoExe = Join-Path $picoRoot 'PICO Connect.exe'
if (-not (Test-Path -LiteralPath $picoExe -PathType Leaf)) { throw "未找到 PICO Connect: $picoExe。请重新运行 install.cmd 选择路径。" }
$vrPath = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
if (-not (Test-Path -LiteralPath $vrPath -PathType Leaf)) { throw '未找到 SteamVR 注册文件，请先安装 SteamVR 并至少启动一次。' }
$vrDoc = Get-Content -Raw -Encoding UTF8 -LiteralPath $vrPath | ConvertFrom-Json
$steamVrDir = @($vrDoc.runtime | Where-Object { $_ } | ForEach-Object { [string]$_ })[0]
if (-not $steamVrDir) { throw 'SteamVR runtime 路径未注册。' }
$vrExe = Join-Path $steamVrDir 'bin\win64\vrstartup.exe'
if (-not (Test-Path -LiteralPath $vrExe -PathType Leaf)) { throw "未找到 SteamVR 启动器: $vrExe" }
$overlayExe = Join-Path $appRoot 'svt_overlay.exe'
$register = Join-Path $appRoot 'register.ps1'
function Normalize([string]$p) { return ($p -replace '\\','/').TrimEnd('/').ToLowerInvariant() }
function RegistrationValues {
    if (-not (Test-Path -LiteralPath $vrPath)) { return @() }
    $d = Get-Content -Raw -Encoding UTF8 -LiteralPath $vrPath | ConvertFrom-Json
    return @($d.external_drivers | Where-Object { $null -ne $_ -and ([string]$_).Trim().Length -gt 0 } | ForEach-Object { [string]$_ })
}
function Start-Shell([string]$exe) { Start-Process -FilePath "$env:WINDIR\explorer.exe" -ArgumentList ('"' + $exe + '"') }
function Start-Program([string]$exe) {
    if ($UseShellLaunch) { Start-Shell $exe } else { Start-Process -FilePath $exe -WorkingDirectory (Split-Path -Parent $exe) | Out-Null }
}
$picoWasRunning = [bool](Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'PICO Connect')
if (-not $picoWasRunning -and -not (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'vrserver')) {
    Write-Host '正在正常启动 PICO Connect...'
    Start-Program $picoExe
    $deadline = (Get-Date).AddSeconds(20)
    while ((Get-Date) -lt $deadline -and -not (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'PICO Connect')) { Start-Sleep -Milliseconds 250 }
    if (-not (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'PICO Connect')) {
        Write-Host '直接启动已退出，尝试通过桌面 Shell 启动 PICO Connect...'
        Start-Shell $picoExe
        Start-Sleep -Seconds 4
    }
    if (-not (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'PICO Connect')) { throw 'PICO Connect 未启动。' }
}
$normProxy = Normalize $proxyDir
$normPico = Normalize (Join-Path $picoRoot 'openvr_driver')
if (-not $picoWasRunning) {
    # PICO writes its official driver entry during startup. Wait for that write
    # so it cannot re-appear and compete with our wrapper after registration.
    $waitUntil = (Get-Date).AddSeconds($PicoRegistrationWaitSeconds)
    while ((Get-Date) -lt $waitUntil) {
        if (@(RegistrationValues) | Where-Object { (Normalize $_) -eq $normPico }) { break }
        Start-Sleep -Milliseconds 100
    }
}
$stableSince = $null
$stabilizeDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $stabilizeDeadline) {
    $vals = @(RegistrationValues)
    $hasProxy = [bool]($vals | Where-Object { (Normalize $_) -eq $normProxy })
    $hasOrig = [bool]($vals | Where-Object { (Normalize $_) -eq $normPico })
    if (-not $hasProxy -or $hasOrig) {
        & $register -Quiet
        $stableSince = $null
    } elseif ($null -eq $stableSince) {
        $stableSince = Get-Date
    } elseif (((Get-Date) - $stableSince).TotalSeconds -ge 2.5) {
        break
    }
    Start-Sleep -Milliseconds 150
}
$vals = @(RegistrationValues)
if (-not ($vals | Where-Object { (Normalize $_) -eq $normProxy }) -or ($vals | Where-Object { (Normalize $_) -eq $normPico }) -or $null -eq $stableSince) { throw '无法把 SteamVR external_drivers 稳定设置为已安装的包装驱动。' }
Write-Host 'SteamVR 外部驱动注册：仅指向本运行版的 pico_proxy_driver。'
$vrReady = [bool](Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'vrserver')
if (-not $vrReady) {
    for ($i = 0; $i -lt ($SteamVrWaitSeconds * 4); $i++) {
        if (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'vrserver') { $vrReady = $true; break }
        Start-Sleep -Milliseconds 250
    }
}
if (-not $vrReady) {
    Write-Host '正在正常启动 SteamVR...'
    Start-Program $vrExe
    for ($i = 0; $i -lt 80; $i++) {
        Start-Sleep -Milliseconds 250
        if (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'vrserver') { $vrReady = $true; break }
    }
}
if (-not $vrReady) { throw 'SteamVR vrserver 未启动，请检查 PICO Connect/SteamVR 窗口。' }
$vals = @(RegistrationValues)
if (-not ($vals | Where-Object { (Normalize $_) -eq $normProxy }) -or ($vals | Where-Object { (Normalize $_) -eq $normPico })) { throw '启动过程中 SteamVR 注册被改动，请重新运行 start.cmd。' }
Write-Host 'PICO Connect + SteamVR 正在使用本运行版的姿态包装驱动。'
Write-Host "运行配置: $dataDir"
if (-not $NoOverlay -and -not (Get-Process -ErrorAction SilentlyContinue | Where-Object ProcessName -eq 'svt_overlay')) {
    Start-Sleep -Seconds 2
    if (Test-Path -LiteralPath $overlayExe -PathType Leaf) {
        Write-Host '正在打开设置界面 Dashboard Overlay...'
        Start-Program $overlayExe
    }
}
