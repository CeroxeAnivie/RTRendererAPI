<#
.SYNOPSIS
Build official RTXPT targets without modifying upstream sources.
.DESCRIPTION
This entry point never changes the verified official source export or shaders.
WithBridge selects hash-locked build-side integration variants, including an
independently audited bounded D3D12 compute PSO cache integration;
their exact sources, single insertions and hashes are independently audited.
Run -CheckPaths for the source identity check without configuring or building.
The JNI adapter is attached separately through CMake's documented project hook.
#>
param(
    [string]$SdkRoot='build/upstream-rtxpt/source',
    [string]$BuildRoot='build/upstream-rtxpt/native',
    [string]$CMakeExecutable='',
    [string[]]$Target=@('RtxptCore'),
    [string]$RuntimeDirectory='build/upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries/bin',
    [ValidateRange(1,10)][double]$MemoryLimitGB=10,
    [switch]$WithBridge,
    [switch]$ConfigureOnly,
    [switch]$CheckPaths
)
$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$repo=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
function Resolve-RtxptCMake([string]$Override,[string]$Repository){
    $origin='-CMakeExecutable'
    if(!$Override){$Override=$env:CMAKE_EXECUTABLE;$origin='CMAKE_EXECUTABLE'}
    $hint='Use -CMakeExecutable, Gradle -PcmakeExecutable=<path>, or set CMAKE_EXECUTABLE.'
    # Keep this in step with the pinned RTXPT CMakeLists.txt.
    $minimum=[version]'4.1.0'
    if($Override){
        $candidates=@([IO.Path]::GetFullPath($Override,$Repository))
    }else{
        $candidates=@(
            Join-Path $Repository 'build/native-build-tools/cmake-4.5.1-windows-x86_64/bin/cmake.exe'
            Get-Command cmake.exe -CommandType Application -All -ErrorAction SilentlyContinue | ForEach-Object Source
            foreach($hive in 'HKCU:','HKLM:'){
                $app=Get-Item -LiteralPath "$hive\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\cmake.exe" -ErrorAction SilentlyContinue
                if($app){$app.GetValue('')}
            }
            foreach($directory in @($env:ProgramFiles,${env:ProgramFiles(x86)})){
                if($directory){Join-Path $directory 'CMake/bin/cmake.exe'}
            }
            # Portable installs can live at <fixed drive>:\CMake without changing PATH.
            foreach($drive in [IO.DriveInfo]::GetDrives()){
                if($drive.DriveType -eq [IO.DriveType]::Fixed){Join-Path $drive.RootDirectory.FullName 'CMake/bin/cmake.exe'}
            }
        ) | Where-Object {$_} | Select-Object -Unique
    }
    $rejected=@()
    foreach($candidate in $candidates){
        if(!(Test-Path -LiteralPath $candidate -PathType Leaf)){
            if($Override){$rejected+="File does not exist: $candidate"}
            continue
        }
        $path=(Resolve-Path -LiteralPath $candidate).Path
        try{
            $PSNativeCommandUseErrorActionPreference=$false
            $output=& $path --version 2>&1
            $code=$LASTEXITCODE
            if($code -ne 0){$rejected+="${path} (--version exit $code)";continue}
            if(($output -join "`n") -match '(?m)^cmake version (\d+\.\d+\.\d+)'){
                $version=[version]$Matches[1]
                if($version -ge $minimum){return $path}
                $rejected+="${path} (version $version)"
            }else{$rejected+="${path} (unrecognized --version output)"}
        }catch{$rejected+="${path} ($($_.Exception.Message))"}
    }
    if($Override){throw "Invalid CMake from $origin. CMake $minimum or newer is required. $($rejected -join '; '). $hint"}
    $detail=if($rejected.Count){" Rejected: $($rejected -join '; ')."}else{''}
    throw "CMake $minimum or newer was not found in the bundled tools, PATH, Windows App Paths, Program Files, or fixed-drive CMake/bin directories.$detail $hint"
}
$cmake=Resolve-RtxptCMake $CMakeExecutable $repo
$source=& (Join-Path $PSScriptRoot 'Assert-RtxptUpstream.ps1') -SdkRoot $SdkRoot
$build=[IO.Path]::GetFullPath($BuildRoot,$repo)
if($WithBridge){
    & (Join-Path $PSScriptRoot 'Assert-RtxptAuthorizedPatches.ps1') -SdkRoot $source.SdkRoot -BuildRoot $build | Out-Null
}
if($CheckPaths){
    [pscustomobject]@{Source=$source;CMake=$cmake;BuildRoot=$build;Targets=$Target;MemoryLimitGB=$MemoryLimitGB}
    return
}
$configure=@('-S',$source.SdkRoot,'-B',$build,'-G','Visual Studio 17 2022','-A','x64')
$expectedCache=@{
    CMAKE_HOME_DIRECTORY=$source.SdkRoot
    CMAKE_GENERATOR='Visual Studio 17 2022'
    CMAKE_GENERATOR_PLATFORM='x64'
    CMAKE_PROJECT_RTXPathTracing_INCLUDE=''
    RTR_BRIDGE_SOURCE=''
    RTR_RUNTIME_DIRECTORY=''
}
if($WithBridge){
    $hook=Join-Path $PSScriptRoot 'RtxptBridgeProject.cmake'
    $bridge=Join-Path $repo 'renderer-rtxpt/src/main/cpp'
    $runtime=[IO.Path]::GetFullPath($RuntimeDirectory,$repo)
    $configure+=@(('-DCMAKE_PROJECT_RTXPathTracing_INCLUDE='+$hook),
        ('-DRTR_BRIDGE_SOURCE='+$bridge),('-DRTR_RUNTIME_DIRECTORY='+$runtime),
        '-DTRACY_ENABLE:BOOL=OFF')
    $expectedCache.CMAKE_PROJECT_RTXPathTracing_INCLUDE=$hook
    $expectedCache.RTR_BRIDGE_SOURCE=$bridge
    $expectedCache.RTR_RUNTIME_DIRECTORY=$runtime
    # Use Tracy's public build option: ON_DEMAND still opens TCP/discovery
    # sockets without a viewer. API boundary/CSV diagnostics are independent.
    $expectedCache.TRACY_ENABLE='OFF'
}else{
    # Clear an earlier bridge configuration when this invocation requests core only.
    $configure+=@('-UCMAKE_PROJECT_RTXPathTracing_INCLUDE','-URTR_BRIDGE_SOURCE','-URTR_RUNTIME_DIRECTORY','-UTRACY_ENABLE')
    # Restore the official export's default when this tree is used core-only.
    $expectedCache.TRACY_ENABLE='ON'
}
$bounded=Join-Path $PSScriptRoot 'Invoke-BoundedBuild.ps1'
$cachePath=Join-Path $build 'CMakeCache.txt'
$configurationReceiptPath=Join-Path $build 'rtrenderer-configuration.json'
$configurationInputs=@($PSCommandPath,
    (Join-Path $PSScriptRoot 'RtxptBridgeProject.cmake'),
    (Join-Path $PSScriptRoot 'RtxptPackagedShaders.cmake'),
    (Join-Path $PSScriptRoot 'PackagedShaderVariants.py'),
    (Join-Path $PSScriptRoot 'RtxptProgressPatch.cmake'),
    (Join-Path $PSScriptRoot 'RtxptOfflinePatch.cmake'),
    (Join-Path $PSScriptRoot 'RtxptPipelineCachePatch.cmake'),
    (Join-Path $PSScriptRoot 'Assert-RtxptAuthorizedPatches.ps1'),
    (Join-Path $PSScriptRoot 'patches/progress-noninteractive.patch'),
    (Join-Path $PSScriptRoot 'patches/streamline-offline-preferences.patch'),
    (Join-Path $PSScriptRoot 'patches/streamline-offline-preferences.json'),
    (Join-Path $PSScriptRoot 'patches/streamline-offline-device.patch'),
    (Join-Path $PSScriptRoot 'patches/streamline-offline-device.json'),
    (Join-Path $PSScriptRoot 'patches/runtime-root-lookup.patch'),
    (Join-Path $PSScriptRoot 'patches/runtime-root-lookup.json'),
    (Join-Path $PSScriptRoot 'patches/embedded-window.patch'),
    (Join-Path $PSScriptRoot 'patches/embedded-window.json'),
    (Join-Path $repo 'renderer-rtxpt/src/main/cpp/CMakeLists.txt'))
$configurationInputs+=@((Join-Path $repo 'renderer-rtxpt/src/main/cpp/rtxpt_d3d12_pipeline_cache.h'))
$fingerprintParts=@($expectedCache.Keys|Sort-Object|ForEach-Object {$_+'='+[string]$expectedCache[$_]})
$fingerprintParts+=@($configurationInputs|ForEach-Object {$_+'='+(Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash})
$configurationFingerprint=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData(
    [Text.Encoding]::UTF8.GetBytes(($fingerprintParts -join [char]10)))).ToLowerInvariant()
$configurationMatches=Test-Path -LiteralPath $cachePath
if($configurationMatches){
    # CMakeCache can survive a failed configure. Only an audited successful
    # receipt for these exact hook/patch inputs authorizes cache reuse.
    $configurationMatches=$false
    if(Test-Path -LiteralPath $configurationReceiptPath){
        try{
            $receipt=Get-Content -LiteralPath $configurationReceiptPath -Raw -Encoding UTF8|ConvertFrom-Json
            $configurationMatches=$receipt.success -eq $true -and $receipt.fingerprint -ceq $configurationFingerprint
            if($configurationMatches -and $WithBridge){
                & (Join-Path $PSScriptRoot 'Assert-RtxptAuthorizedPatches.ps1') -SdkRoot $source.SdkRoot -BuildRoot $build -RequireGenerated | Out-Null
            }
        }catch{$configurationMatches=$false}
    }
}
if($configurationMatches){
    $cache=@{}
    foreach($line in Get-Content -LiteralPath $cachePath -Encoding UTF8){
        if($line -match '^([^#/:][^:]*):[^=]+=(.*)$'){$cache[$Matches[1]]=$Matches[2]}
    }
    foreach($key in $expectedCache.Keys){
        $actual=if($cache.ContainsKey($key)){[string]$cache[$key]}else{''}
        $expected=[string]$expectedCache[$key]
        if($key -ne 'CMAKE_GENERATOR' -and $key -ne 'CMAKE_GENERATOR_PLATFORM'){
            $actual=$actual.Replace('\','/').TrimEnd('/')
            $expected=$expected.Replace('\','/').TrimEnd('/')
        }
        if(-not [string]::Equals($actual,$expected,[StringComparison]::OrdinalIgnoreCase)){
            $configurationMatches=$false
            break
        }
    }
}
if($ConfigureOnly -or -not $configurationMatches){
    if(Test-Path -LiteralPath $configurationReceiptPath){Remove-Item -LiteralPath $configurationReceiptPath}
    & $bounded -FilePath $cmake -WorkingDirectory $repo -MemoryLimitGB $MemoryLimitGB `
        -ArgumentList $configure
    if($LASTEXITCODE -ne 0){throw 'Official RTXPT configuration failed.'}
}else{
    Write-Host 'Reusing matching upstream CMake configuration; the build system still checks source dependencies.'
}
& (Join-Path $PSScriptRoot 'Assert-RtxptUpstream.ps1') -SdkRoot $SdkRoot | Out-Null
if($WithBridge){
    & (Join-Path $PSScriptRoot 'Assert-RtxptAuthorizedPatches.ps1') -SdkRoot $source.SdkRoot -BuildRoot $build -RequireGenerated | Out-Null
}
[IO.File]::WriteAllText($configurationReceiptPath,
    ([pscustomobject]@{format='rtr-successful-cmake-configuration-v1';success=$true;fingerprint=$configurationFingerprint}|ConvertTo-Json),
    [Text.UTF8Encoding]::new($false))
if($ConfigureOnly){return}
$arguments=@('--build',$build,'--config','Release','--parallel','1','--target')+$Target
$oldCompilerOptions=$env:_CL_
try{
    # Toolchain input encoding and concurrency are host build settings, not core changes.
    $env:_CL_=($oldCompilerOptions+' /utf-8 /MP1').Trim()
    & $bounded -FilePath $cmake -WorkingDirectory $repo -MemoryLimitGB $MemoryLimitGB -ArgumentList $arguments
    $buildExit=$LASTEXITCODE
}finally{
    $env:_CL_=$oldCompilerOptions
}
if($buildExit -ne 0){throw 'Official RTXPT target build failed.'}
& (Join-Path $PSScriptRoot 'Assert-RtxptUpstream.ps1') -SdkRoot $SdkRoot
if($WithBridge){
    & (Join-Path $PSScriptRoot 'Assert-RtxptAuthorizedPatches.ps1') -SdkRoot $source.SdkRoot -BuildRoot $build -RequireGenerated
}
