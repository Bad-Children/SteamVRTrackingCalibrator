# Internal helper for the installed runtime copy: keep SteamVR's per-user
# external_drivers pointing at this copy's pico_proxy_driver.
[CmdletBinding()]
param([switch]$Quiet)
$ErrorActionPreference = 'Stop'
$appRoot = $PSScriptRoot
$proxyDir = Join-Path $appRoot 'pico_proxy_driver'
if (-not (Test-Path -LiteralPath (Join-Path $proxyDir 'driver.vrdrivermanifest') -PathType Leaf)) { throw 'Runtime is not installed correctly: pico_proxy_driver/manifest missing. Run install.cmd first.' }
$vrPath = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
if (-not (Test-Path -LiteralPath $vrPath -PathType Leaf)) { throw 'SteamVR registration not found. Start SteamVR once so it creates openvrpaths.vrpath.' }
$backupDir = Join-Path $appRoot 'state\backups'
New-Item -ItemType Directory -Force -Path $backupDir | Out-Null
$stateFile = Join-Path $backupDir 'openvrpaths_backup.json'
function Normalize([string]$p) { return ($p -replace '\\','/').TrimEnd('/').ToLowerInvariant() }
$doc = Get-Content -Raw -Encoding UTF8 -LiteralPath $vrPath | ConvertFrom-Json
$rawCurrent = $doc.external_drivers
$current = @($rawCurrent | Where-Object { $null -ne $_ -and ([string]$_).Trim().Length -gt 0 } | ForEach-Object { [string]$_ })
$proxyValue = (($proxyDir -replace '\\','/').TrimEnd('/')) + '/'
if (Test-Path -LiteralPath $stateFile -PathType Leaf) {
    $backup = Get-Content -Raw -Encoding UTF8 -LiteralPath $stateFile | ConvertFrom-Json
    $original = @($backup.original_external_drivers | Where-Object { $null -ne $_ -and ([string]$_).Trim().Length -gt 0 } | ForEach-Object { [string]$_ })
    $originalWasNull = [bool]$backup.original_external_drivers_was_null
} else {
    # The first installation stores the official state. Never store an old
    # development/SVT wrapper registration as an "original" driver.
    $original = @($current | Where-Object { (Normalize $_) -notmatch '/pico_proxy_driver$' })
    $originalWasNull = ($original.Count -eq 0)
    $save = [ordered]@{
        created_utc = [DateTime]::UtcNow.ToString('o')
        vrpath = $vrPath
        original_external_drivers = @($original)
        original_external_drivers_was_null = $originalWasNull
        installed_wrapper = $proxyValue
    }
    [IO.File]::WriteAllText($stateFile, ($save | ConvertTo-Json -Depth 8) + "`n", [Text.UTF8Encoding]::new($false))
}
$next = New-Object System.Collections.Generic.List[string]
foreach ($entry in $original) {
    $norm = Normalize $entry
    if ($norm -eq (Normalize $proxyValue)) { continue }
    if ($norm -match '/pico_proxy_driver$') { continue }
    # PICO adds this path when it starts. Keep backup intact but omit the
    # official driver from the active list so SteamVR loads ONLY our wrapper.
    if ($norm -match '/openvr_driver$') { continue }
    $next.Add($entry)
}
$next.Add($proxyValue)
$doc.external_drivers = @($next.ToArray())
[IO.File]::WriteAllText($vrPath, ($doc | ConvertTo-Json -Depth 12) + "`n", [Text.UTF8Encoding]::new($false))
if (-not $Quiet) { Write-Host "SteamVR external driver -> installed wrapper: $proxyValue" }
