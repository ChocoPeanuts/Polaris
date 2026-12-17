param([switch]$Build,[ValidateSet('Debug','Release')][string]$Configuration='Release')
$ErrorActionPreference='Stop'
$projectRoot=Join-Path $PSScriptRoot 'Polaris'
$qtRoot=Join-Path $PSScriptRoot '.native-build/qt'
$nativeConfiguration=if($Configuration -eq 'Debug'){'RelWithDebInfo'}else{'Release'}
$application=Join-Path $PSScriptRoot ".native-build/desktop/$nativeConfiguration/polaris_desktop.exe"
if($Build){
    & (Join-Path $PSScriptRoot 'build_polaris.ps1') -Configuration $nativeConfiguration
}
if(!(Test-Path -LiteralPath $application)){throw 'C++ application is not built. Run launch_polaris.ps1 -Build once.'}
$env:PATH=(Join-Path $qtRoot 'bin')+';'+$env:PATH
$env:QT_PLUGIN_PATH=Join-Path $qtRoot 'plugins'
Start-Process -FilePath $application -WorkingDirectory $projectRoot -WindowStyle Hidden
