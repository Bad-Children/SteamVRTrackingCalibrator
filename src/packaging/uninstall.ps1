[CmdletBinding()]
param([switch]$RemoveLocalLinks)
$ErrorActionPreference = 'Stop'
$appRoot = $PSScriptRoot
$stateFile = Join-Path $appRoot 'state\backups\openvrpaths_backup.json'
$vrPath = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
if (-not (Test-Path -LiteralPath $stateFile -PathType Leaf)) { throw "未找到注册备份: $stateFile" }
if (-not (Test-Path -LiteralPath $vrPath -PathType Leaf)) { throw "未找到 SteamVR 注册文件: $vrPath" }
$backup = Get-Content -Raw -Encoding UTF8 -LiteralPath $stateFile | ConvertFrom-Json
$original = @($backup.original_external_drivers | Where-Object { $null -ne $_ -and ([string]$_).Trim().Length -gt 0 } | ForEach-Object { [string]$_ })
$doc = Get-Content -Raw -Encoding UTF8 -LiteralPath $vrPath | ConvertFrom-Json
if ($original.Count -eq 0 -and [bool]$backup.original_external_drivers_was_null) { $doc.external_drivers = $null } else { $doc.external_drivers = @($original) }
[IO.File]::WriteAllText($vrPath, ($doc | ConvertTo-Json -Depth 12) + "`n", [Text.UTF8Encoding]::new($false))
Write-Host '已恢复安装前的 SteamVR external_drivers 注册。'
if ($RemoveLocalLinks) {
    $resources = Join-Path $appRoot 'pico_proxy_driver\resources'
    if (Test-Path -LiteralPath $resources) {
        $item = Get-Item -Force -LiteralPath $resources
        if ($item.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) { cmd /c rmdir "$resources" | Out-Null }
    }
    Get-ChildItem -LiteralPath (Join-Path $appRoot 'pico_proxy_driver\bin\win64') -Filter 'driver_pico_original.dll' -ErrorAction SilentlyContinue | ForEach-Object {
        if ($_.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) { Remove-Item -LiteralPath $_.FullName -Force }
    }
    Write-Host '已移除本地符号链接/Junction（保留配置和其他文件）。'
}
Write-Host '正常关闭并重启 PICO Connect/SteamVR 后即恢复官方驱动流程。'
