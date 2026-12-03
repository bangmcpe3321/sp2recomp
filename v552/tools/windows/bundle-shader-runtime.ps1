param(
    [Parameter(Mandatory=$true)][string]$CompilerDirectory,
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [string]$DotnetDirectory=(Join-Path $env:ProgramFiles 'dotnet')
)
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $OutputDirectory){throw 'Choose a new output directory.'}
$framework=Join-Path $DotnetDirectory 'shared\Microsoft.NETCore.App'
$version=Get-ChildItem -LiteralPath $framework -Directory | Where-Object {$_.Name -match '^10\.0\.\d+$'} | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1
if(!$version){throw 'A Windows x64 .NET 10 runtime is required on the packaging PC.'}
$fxr=Join-Path $DotnetDirectory ('host\fxr\'+$version.Name)
if(!(Test-Path -LiteralPath (Join-Path $fxr 'hostfxr.dll'))){throw 'Matching hostfxr missing.'}
New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
$files=@('Gommon.dll','Humanizer.dll','Microsoft.IO.RecyclableMemoryStream.dll','MsgPack.dll','Ryujinx.Common.dll','Ryujinx.Graphics.Shader.dll','Spv.Generator.dll','System.CodeDom.dll','spirv_harness.dll','spirv_harness.deps.json','spirv_harness.runtimeconfig.json','spirv-val.exe')
foreach($file in $files){Copy-Item -LiteralPath (Join-Path $CompilerDirectory $file) -Destination $OutputDirectory}
$runtime=Join-Path $OutputDirectory 'runtime'
New-Item -ItemType Directory -Path $runtime | Out-Null
Copy-Item -LiteralPath (Join-Path $DotnetDirectory 'dotnet.exe') -Destination $runtime
foreach($name in @('LICENSE.txt','ThirdPartyNotices.txt')) {Copy-Item -LiteralPath (Join-Path $DotnetDirectory $name) -Destination $runtime}
foreach($pair in @(@($version.FullName,('shared\Microsoft.NETCore.App\'+$version.Name)),@($fxr,('host\fxr\'+$version.Name)))) {
    $dest=Join-Path $runtime $pair[1]
    New-Item -ItemType Directory -Path (Split-Path -Parent $dest) -Force | Out-Null
    Copy-Item -LiteralPath $pair[0] -Destination $dest -Recurse
}
$root=(Resolve-Path -LiteralPath $OutputDirectory).Path
$records=@(Get-ChildItem -LiteralPath $runtime -File -Recurse | ForEach-Object {
    if($_.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Linked runtime file'}
    [ordered]@{path=$_.FullName.Substring($root.Length+1).Replace('\','/');sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()}
})
[ordered]@{version=1;deployment='private-runtime';framework='Microsoft.NETCore.App';runtime_version=$version.Name;rid='win-x64';requires_installed_dotnet=$false;files=$records} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $root 'bundled-runtime.json') -Encoding UTF8
Write-Output "Bundled shader compiler with private .NET $($version.Name): $root"
