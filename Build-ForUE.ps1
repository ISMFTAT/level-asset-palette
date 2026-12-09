param(
    [Parameter(Mandatory = $true)][string] $EngineRoot
)

$ErrorActionPreference = 'Stop'
$uat = (Resolve-Path -LiteralPath (Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat')).Path
$versionFile = Join-Path $EngineRoot 'Engine/Build/Build.version'
$version = Get-Content -LiteralPath $versionFile -Raw | ConvertFrom-Json
$versionName = '{0}.{1}.{2}' -f $version.MajorVersion, $version.MinorVersion, $version.PatchVersion
$plugin = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot 'Plugins/DualMapEditor/DualMapEditor.uplugin')).Path
$buildId = [Guid]::NewGuid().ToString('N').Substring(0, 8)
$output = Join-Path $PSScriptRoot "Builds/UE-$versionName-Win64-$buildId/DualMapEditor"
& $uat -WaitForUATMutex BuildPlugin "-Plugin=$plugin" "-Package=$output" -TargetPlatforms=Win64
if ($LASTEXITCODE -ne 0) {
    throw "Unreal BuildPlugin failed for UE $versionName (exit code $LASTEXITCODE)."
}
Write-Output "Built plugin for UE $versionName at $output"
