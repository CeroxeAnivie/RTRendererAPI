<#
.SYNOPSIS
Build the external API adapter against the verified, unmodified RTXPT release.
.DESCRIPTION
8.0 permits audited integration variants for noninteractive startup, network policy,
embedded runtime/window behavior, bounded D3D12 compute PSO persistence, and
fence-safe D3D12 upload pool maintenance.
No shader source injection or rendering/lighting algorithm changes are made.
Legacy overlay build arguments are intentionally unsupported.
#>
param(
    [string]$SdkRoot='build/upstream-rtxpt/source',
    [string]$BuildRoot='build/upstream-rtxpt/native',
    [string]$CMakeExecutable='',
    [ValidateRange(1,10)][double]$MemoryLimitGB=10,
    [switch]$ConfigureOnly,
    [switch]$CheckPaths
)
$ErrorActionPreference='Stop'
$buildArguments=@{
    SdkRoot=$SdkRoot;BuildRoot=$BuildRoot;CMakeExecutable=$CMakeExecutable
    MemoryLimitGB=$MemoryLimitGB;Target=@('rtrenderer_rtxpt','rtrenderer_jvm_host')
    WithBridge=$true;ConfigureOnly=$ConfigureOnly;CheckPaths=$CheckPaths
}
& (Join-Path $PSScriptRoot 'Build-RtxptUpstream.ps1') @buildArguments
if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
