[CmdletBinding()]
param(
    [string]$PicoRoot = '',
    [switch]$Pick,
    [switch]$RegisterOnly,
    [switch]$NoRegister,
    [switch]$NoStart,
    [switch]$UseShellLaunch
)
$ErrorActionPreference = 'Stop'
$appRoot = $PSScriptRoot
$proxyDir = Join-Path $appRoot 'pico_proxy_driver'
$wrapperDll = Join-Path $proxyDir 'bin\win64\driver_pico.dll'
$backendLink = Join-Path $proxyDir 'bin\win64\driver_pico_original.dll'
$resourcesLink = Join-Path $proxyDir 'resources'
$dataDir = Join-Path $appRoot 'data'
if (-not (Test-Path -LiteralPath $wrapperDll -PathType Leaf)) { throw "发布包不完整: $wrapperDll" }

function Test-PicoRoot([string]$root) {
    if (-not $root) { return $false }
    return (Test-Path -LiteralPath (Join-Path $root 'openvr_driver\bin\win64\driver_pico.dll') -PathType Leaf) -and
           (Test-Path -LiteralPath (Join-Path $root 'openvr_driver\resources\driver.vrresources') -PathType Leaf)
}
function Resolve-PicoCandidate([string]$candidate) {
    if (-not $candidate) { return $null }
    $candidate = $candidate.Trim().Trim('"')
    $file = $candidate
    if (Test-Path -LiteralPath $candidate -PathType Leaf) { $file = $candidate } else { $file = $null }
    $dirs = New-Object System.Collections.Generic.List[string]
    if ($file) { $dirs.Add((Split-Path -Parent $file)) } else { $dirs.Add($candidate) }
    foreach ($d in @($dirs.ToArray())) {
        $leaf = Split-Path -Leaf $d
        if ($leaf -ieq 'openvr_driver' -or $leaf -ieq 'bin' -or $leaf -ieq 'win64') {
            $p = $d
            for ($i = 0; $i -lt 4; $i++) { $p = Split-Path -Parent $p }
            $dirs.Add($p)
        }
    }
    foreach ($d in @($dirs.ToArray())) { if ($d -and (Test-PicoRoot $d)) { return (Resolve-Path -LiteralPath $d).Path } }
    return $null
}
function Find-PicoRoots {
    $found = New-Object System.Collections.Generic.List[string]
    # 1. Registry entry of the installed PICO Connect (works with custom drives).
    $keys = @('HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*','HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*','HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*')
    foreach ($key in $keys) {
        foreach ($app in @(Get-ItemProperty -Path $key -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -match '^PICO\s*(Connect|互联)|^PICO Connect' })) {
            foreach ($raw in @($app.InstallLocation, $app.DisplayIcon, $app.UninstallString)) {
                if (-not $raw) { continue }
                $clean = ([string]$raw).Trim()
                if ($clean.StartsWith('"')) { $clean = $clean.Substring(1); $q = $clean.IndexOf('"'); if ($q -gt 0) { $clean = $clean.Substring(0, $q) } }
                else { $clean = ($clean -replace ',\s*\d+\s*$','') }
                if ($clean -match '\.exe') { $clean = $clean -replace ',\s*\d+\s*$','' }
                $resolved = Resolve-PicoCandidate $clean
                if ($resolved -and -not ($found -contains $resolved)) { $found.Add($resolved) }
            }
        }
    }
    # 2. A running PICO Connect process, including manual/nonstandard installs.
    foreach ($proc in @(Get-Process -Name 'PICO Connect' -ErrorAction SilentlyContinue)) {
        if ($proc.Path) {
            $resolved = Resolve-PicoCandidate $proc.Path
            if ($resolved -and -not ($found -contains $resolved)) { $found.Add($resolved) }
        }
    }
    # 3. Common locations as a fallback.
    $pf = $env:ProgramFiles; $pf86 = [Environment]::GetFolderPath('ProgramFilesX86')
    foreach ($candidate in @((Join-Path $pf 'PICO Connect'), (Join-Path $pf86 'PICO Connect'), 'D:\Program Files\PICO Connect', 'D:\Program Files (x86)\PICO Connect')) {
        $resolved = Resolve-PicoCandidate $candidate
        if ($resolved -and -not ($found -contains $resolved)) { $found.Add($resolved) }
    }
    return @($found.ToArray())
}
function Select-PicoRootInteractive {
    Write-Host '请选择 PICO Connect 安装目录（包含 openvr_driver 的那个文件夹）。'
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
        $dialog.Description = '选择 PICO Connect 安装目录'
        $dialog.ShowNewFolderButton = $false
        if ($dialog.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $dialog.SelectedPath }
    } catch {
        Write-Host '文件夹选择窗口不可用，将使用命令行输入。'
    }
    return (Read-Host '请输入 PICO Connect 路径（例如 D:\Program Files\PICO Connect）')
}

if ($RegisterOnly) {
    if (-not (Test-Path -LiteralPath $backendLink) -or -not (Test-Path -LiteralPath $resourcesLink)) { throw '尚未安装 PICO 链接，请先运行 install.cmd。' }
    & (Join-Path $appRoot 'register.ps1')
    exit 0
}

$resolvedPico = $null
if ($PicoRoot) {
    $resolvedPico = Resolve-PicoCandidate $PicoRoot
    if (-not $resolvedPico) { throw "指定的 PICO 路径无效或不是 PICO Connect 安装目录: $PicoRoot" }
} else {
    $stored = Join-Path $dataDir 'pico_path.txt'
    if (-not $Pick -and (Test-Path -LiteralPath $stored -PathType Leaf)) {
        $saved = (Get-Content -Raw -LiteralPath $stored).Trim()
        if (Test-PicoRoot $saved) { $resolvedPico = $saved }
    }
    if (-not $Pick -and -not $resolvedPico) {
        $candidates = @(Find-PicoRoots)
        if ($candidates.Count -gt 0) { $resolvedPico = $candidates[0] }
        if ($candidates.Count -gt 1) { Write-Host "发现多个 PICO 路径，使用: $resolvedPico （可用 -PicoRoot 或 -Pick 手动选择）" }
    }
    if ($Pick -or -not $resolvedPico) {
        do {
            $chosen = Select-PicoRootInteractive
            $resolvedPico = Resolve-PicoCandidate $chosen
            if (-not $resolvedPico) { Write-Warning "该路径不是有效的 PICO Connect 安装目录: $chosen" }
        } while (-not $resolvedPico)
    }
}
$origDll = Join-Path $resolvedPico 'openvr_driver\bin\win64\driver_pico.dll'
$origBin = Split-Path -Parent $origDll
$origResources = Join-Path $resolvedPico 'openvr_driver\resources'
New-Item -ItemType Directory -Force -Path $dataDir, (Split-Path -Parent $backendLink) | Out-Null
Write-Host "使用 PICO Connect: $resolvedPico"

# Back-end genuine driver. Prefer a symlink (follows PICO updates); if Windows
# policy disallows symlink creation without Developer Mode/admin, copy the DLL
# and its small runtime dependencies locally exactly as Windows loader needs.
$needCreate = $true
if (Test-Path -LiteralPath $backendLink) {
    $item = Get-Item -Force -LiteralPath $backendLink
    if ($item.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) {
        $target = $item.Target
        if ($target -is [array]) { $target = $target[0] }
        if ($target -and ([IO.Path]::GetFullPath([string]$target)).TrimEnd('\') -ieq $origDll.TrimEnd('\')) { $needCreate = $false; Write-Host 'PICO 原版驱动符号链接已存在且有效。' }
        else { Remove-Item -LiteralPath $backendLink -Force }
    } else { Remove-Item -LiteralPath $backendLink -Force }
}
if ($needCreate) {
    $linked = $false
    try {
        New-Item -ItemType SymbolicLink -Path $backendLink -Target $origDll -ErrorAction Stop | Out-Null
        $linked = $true
        Write-Host '已建立原版 PICO 驱动符号链接（只引用，不修改 PICO）。'
    } catch {
        $runtimeBin = Split-Path -Parent $backendLink
        foreach ($name in @('ps_steamvr_driver_sdk.dll','ps_common.dll','ps_base.dll','parfait.dll','libusb-1.0.dll')) {
            $src = Join-Path $origBin $name
            if (Test-Path -LiteralPath $src -PathType Leaf) {
                Copy-Item -LiteralPath $src -Destination (Join-Path $runtimeBin $name) -Force
            }
        }
        Copy-Item -LiteralPath $origDll -Destination $backendLink -Force
        Write-Warning '当前账户不能创建符号链接，已改为复制原版驱动及依赖到本地运行版。'
    }
}

# SteamVR loads the resources beside the manifest (icons/input/render models).
$needResources = $true
if (Test-Path -LiteralPath $resourcesLink) {
    $item = Get-Item -Force -LiteralPath $resourcesLink
    if ($item.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) {
        $target = $item.Target
        if ($target -is [array]) { $target = $target[0] }
        if ($target -and ([IO.Path]::GetFullPath([string]$target)).TrimEnd('\') -ieq $origResources.TrimEnd('\')) { $needResources = $false; Write-Host 'PICO resources Junction 已存在且有效。' }
        else { cmd /c rmdir "$resourcesLink" | Out-Null }
    } else { throw "拒绝覆盖非链接目录: $resourcesLink" }
}
if ($needResources) {
    try {
        New-Item -ItemType Junction -Path $resourcesLink -Target $origResources -ErrorAction Stop | Out-Null
        Write-Host '已建立 resources 目录 Junction（只读引用 PICO 资源）。'
    } catch {
        Copy-Item -LiteralPath $origResources -Destination $resourcesLink -Recurse -Force
        Write-Warning 'Junction 创建失败，已复制 PICO resources 到运行版本地目录。'
    }
}
[IO.File]::WriteAllText((Join-Path $dataDir 'pico_path.txt'), $resolvedPico + "`n", [Text.UTF8Encoding]::new($false))
if (-not $NoRegister) { & (Join-Path $appRoot 'register.ps1') }
Write-Host '安装完成：链接/资源引用、配置文件已准备，SteamVR 注册已指向本运行版。'
if (-not $NoStart) {
    & (Join-Path $appRoot 'start.ps1') -UseShellLaunch:$UseShellLaunch
}
