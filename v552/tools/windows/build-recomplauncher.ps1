param([string]$OutputDirectory=(Join-Path $PSScriptRoot '../../build/windows-recomplauncher'))
$ErrorActionPreference='Stop'
$common=Join-Path $PSScriptRoot 'launcher'
$separate=Join-Path $PSScriptRoot 'recomplauncher'
$framework=Join-Path $env:WINDIR 'Microsoft.NET/Framework64/v4.0.30319'
$compiler=Join-Path $framework 'csc.exe'
if(!(Test-Path -LiteralPath $compiler)){throw 'Install .NET Framework 4.8 to build the Windows launcher.'}
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$OutputDirectory=(Resolve-Path -LiteralPath $OutputDirectory).Path
. (Join-Path $PSScriptRoot 'shader-compatibility.ps1')
$compatibility=Write-ShaderCompatibilitySource -Project (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -OutputDirectory $OutputDirectory
$output=Join-Path $OutputDirectory 'sp2recomp-helper.exe'
if(Test-Path -LiteralPath $output){throw 'This separate launcher build already exists. Choose a new output directory.'}
$compilerArguments=@('/nologo','/target:winexe','/platform:x64','/optimize+','/warn:4','/main:Sp2Recomp.SeparateLauncher.Entry',"/out:$output", "/win32manifest:$common/launcher.manifest", "/win32icon:$common/assets/launcher-icon.ico", "/resource:$common/assets/launcher-icon.png,LauncherIcon.png", "/resource:$separate/MainWindow.xaml,MainWindow.xaml", "/resource:$common/assets/session-art.png,SessionArt.png")
foreach($name in @('System','System.Core','System.Xml','System.Runtime.Serialization','System.Windows.Forms','System.Drawing','System.Xaml')){$compilerArguments+="/reference:$framework/$name.dll"}
foreach($name in @('WindowsBase','PresentationCore','PresentationFramework')){$compilerArguments+="/reference:$framework/WPF/$name.dll"}
foreach($name in @('Launcher','LauncherTests','InputOptions','Development','Preparation','ShaderCachePack','PipelinePreparation','LaunchProgress','Hactool','HactoolPage','RecompLauncher','Nup','Nso')){$compilerArguments+=Join-Path $common ($name+'.cs')}
$compilerArguments+=Join-Path $separate 'Entry.cs'
$compilerArguments+=Join-Path $separate 'AssemblyInfo.cs'
$compilerArguments+=$compatibility
try {
    & $compiler @compilerArguments
    if($LASTEXITCODE -ne 0){throw 'Separate launcher compilation failed.'}
} finally {Remove-Item -LiteralPath $compatibility}
$langViSrc=Join-Path $common 'lang/vi/romfs'
if(Test-Path -LiteralPath $langViSrc) {
    $langViDst=Join-Path $OutputDirectory 'lang/vi/romfs'
    New-Item -ItemType Directory -Path $langViDst -Force | Out-Null
    Copy-Item -Path (Join-Path $langViSrc '*') -Destination $langViDst -Recurse -Force
}
$promptsSrc=Join-Path $common 'prompts'
if(Test-Path -LiteralPath $promptsSrc) {
    $promptsDst=Join-Path $OutputDirectory 'prompts'
    New-Item -ItemType Directory -Path $promptsDst -Force | Out-Null
    Copy-Item -Path (Join-Path $promptsSrc '*') -Destination $promptsDst -Recurse -Force
}
$seedSrc=Join-Path $common 'seed/known-pipelines-v1.bin'
if(Test-Path -LiteralPath $seedSrc) {
    $seedDstDir=Join-Path $OutputDirectory 'seed'
    New-Item -ItemType Directory -Path $seedDstDir -Force | Out-Null
    Copy-Item -LiteralPath $seedSrc -Destination (Join-Path $seedDstDir 'known-pipelines-v1.bin') -Force
}
Write-Output "Built separately: $output"
