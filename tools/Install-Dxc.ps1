[CmdletBinding()]
param([string]$Proxy='')

$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$version='1.10.2611.19'
$archiveSha256='c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113'
$files=@{
    'dxc.exe'='B72F208E5DF4D40C7EB52A241942F49F88DCCC377AF6701B4B575F80A8B1CC0C'
    'dxcompiler.dll'='518CCA724267F5D89E1AB5610B70CDCB29311ED65BB9F20CE956F451E7245238'
    'dxil.dll'='5F85C590A2580C261C8969D1667B8FFEB9BD4BB4E983E067EC880AE4E7039B85'
}
$repo=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$toolRoot=Join-Path $repo 'build/toolchain/dxc-1.10.2611'
$binaryDirectory=Join-Path $toolRoot 'bin/x64'
$compiler=Join-Path $binaryDirectory 'dxc.exe'
$archive=Join-Path $repo 'build/toolchain/dxc_2026_11_26.zip'

function Test-InstalledDxc {
    if(!(Test-Path -LiteralPath $compiler -PathType Leaf)){return $false}
    foreach($name in $files.Keys){
        $path=Join-Path $binaryDirectory $name
        if(!(Test-Path -LiteralPath $path -PathType Leaf) -or
            (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -cne $files[$name]){return $false}
    }
    $versionOutput=(& $compiler --version 2>&1) -join "`n"
    return $LASTEXITCODE -eq 0 -and $versionOutput.Contains($version)
}

if(Test-InstalledDxc){
    [pscustomobject]@{Compiler=$compiler;Version=$version;ArchiveSha256=$archiveSha256;AlreadyInstalled=$true}
    return
}

$toolchainRoot=[IO.Path]::GetFullPath((Join-Path $repo 'build/toolchain'))
$resolvedToolRoot=[IO.Path]::GetFullPath($toolRoot)
if(!$resolvedToolRoot.StartsWith($toolchainRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){
    throw 'DXC install directory must stay inside build/toolchain.'
}
if(Test-Path -LiteralPath $toolRoot){Remove-Item -LiteralPath $toolRoot -Recurse -Force}
if(Test-Path -LiteralPath $archive){Remove-Item -LiteralPath $archive -Force}
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $archive) | Out-Null
$installed=$false
try{
    $download=@{
        Uri='https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip'
        OutFile=$archive
    }
    if(!$Proxy){$Proxy=$env:HTTPS_PROXY}
    if(!$Proxy){$Proxy=$env:HTTP_PROXY}
    if($Proxy){$download.Proxy=$Proxy}
    Invoke-WebRequest @download
    $downloadSha256=(Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    if($downloadSha256 -cne $archiveSha256){throw ('DXC release SHA-256 mismatch: '+$downloadSha256)}

    Expand-Archive -LiteralPath $archive -DestinationPath $toolRoot
    foreach($name in $files.Keys){
        $path=Join-Path $binaryDirectory $name
        if(!(Test-Path -LiteralPath $path -PathType Leaf) -or
            (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -cne $files[$name]){
            throw ('DXC release file verification failed: '+$name)
        }
    }
    $versionOutput=(& $compiler --version 2>&1) -join "`n"
    if($LASTEXITCODE -ne 0 -or !$versionOutput.Contains($version)){
        throw ('Unexpected DXC version: '+$versionOutput)
    }
    $installed=$true
    [pscustomobject]@{Compiler=$compiler;Version=$version;ArchiveSha256=$archiveSha256;AlreadyInstalled=$false}
}finally{
    if(Test-Path -LiteralPath $archive){Remove-Item -LiteralPath $archive -Force}
    if(!$installed -and (Test-Path -LiteralPath $toolRoot)){Remove-Item -LiteralPath $toolRoot -Recurse -Force}
}
