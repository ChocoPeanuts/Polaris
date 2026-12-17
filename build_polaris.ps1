param(
    [ValidateSet('Debug','Release','RelWithDebInfo')][string]$Configuration='Release',
    [ValidateSet('Build','Rebuild','Clean')][string]$Action='Build',
    [string]$PackageDirectory,
    [switch]$Package,
    [ValidateRange(1,16)][int]$Jobs=1,
    [switch]$CreateZip
)
$ErrorActionPreference='Stop'
$sourceRoot=Join-Path $PSScriptRoot 'Polaris'
$buildRoot=Join-Path $PSScriptRoot '.native-build/desktop'
$cmake=Join-Path $PSScriptRoot '.native-build/deps/cmake/data/bin/cmake.exe'
$buildOptions=@('--parallel',"$Jobs",'--','/nr:false')
if($CreateZip -and !$Package -and !$PackageDirectory){throw 'CreateZip requires Package or PackageDirectory.'}
if(!(Test-Path -LiteralPath $cmake)){throw 'Native CMake is missing.'}
if($Package -or $PackageDirectory){
    if($Configuration -ne 'Release' -or $Action -eq 'Clean'){throw 'Packaging requires a Release Build or Rebuild.'}
    if(!$PackageDirectory){
        $project=Get-Content -LiteralPath (Join-Path $sourceRoot 'CMakeLists.txt') -Raw
        $version=[regex]::Match($project,'(?im)^\s*project\s*\(\s*Polaris\s+VERSION\s+(\d+\.\d+\.\d+)(?=\s|\))')
        if(!$version.Success){throw 'Cannot read the Polaris project version from CMakeLists.txt.'}
        $PackageDirectory=Join-Path (Split-Path -Parent $PSScriptRoot) ("outputs/Polaris-"+$version.Groups[1].Value+"-Windows-x64")
    }
    $PackageDirectory=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PackageDirectory)
    if((Test-Path -LiteralPath $PackageDirectory) -or (Test-Path -LiteralPath ($PackageDirectory+'.zip')) -or (Test-Path -LiteralPath ($PackageDirectory+'.exe'))){throw 'Choose a new package directory; existing packages are not overwritten.'}
}
$targets=@('polaris_desktop')
if($PackageDirectory){$targets+=@('polaris_native','polaris_bundle_builder')}
Push-Location -LiteralPath $sourceRoot
try{
    & $cmake --preset desktop-windows
    if($LASTEXITCODE -ne 0){throw 'CMake configuration failed.'}
    if($Action -eq 'Clean'){
        & $cmake --build $buildRoot --config $Configuration --target clean @buildOptions
    }elseif($Action -eq 'Rebuild'){
        & $cmake --build $buildRoot --config $Configuration --target @targets --clean-first @buildOptions
    }else{
        & $cmake --build $buildRoot --config $Configuration --target @targets @buildOptions
    }
    if($LASTEXITCODE -ne 0){throw "C++ $Action failed."}
    if($PackageDirectory){
        # The installed file set is only an intermediate for the single EXE. It is staged in the build
        # area and replaced on every run; -CreateZip keeps it beside the EXE as the folder distribution.
        $stage=if($CreateZip){$PackageDirectory}else{Join-Path $PSScriptRoot ('.native-build/package/'+(Split-Path -Leaf $PackageDirectory))}
        if(!$CreateZip -and (Test-Path -LiteralPath $stage)){Remove-Item -LiteralPath $stage -Recurse -Force}
        & $cmake --install $buildRoot --config Release --prefix $stage
        if($LASTEXITCODE -ne 0){throw 'Deployment failed; no EXE was created.'}
        foreach($relative in @('bin/polaris_desktop.exe','bin/polaris_native.exe','bin/Qt6Core.dll','bin/Qt6Gui.dll','bin/Qt6Widgets.dll','bin/Qt6Network.dll','bin/vcruntime140.dll','bin/msvcp140.dll','plugins/platforms/qwindows.dll','bin/data/settings_schema.json','bin/data/application_schema.json','bin/data/jp.json','bin/data/en.json','README.md','Polaris_Technical_Specification.md','share/licenses/Qt/Qt_LICENSES.txt')){
            if(!(Test-Path -LiteralPath (Join-Path $stage $relative) -PathType Leaf)){throw "Missing package file: $relative"}
        }
        foreach($relative in @('bin/vc_redist.x64.exe','bin/dxcompiler.dll','bin/dxil.dll','bin/d3dcompiler_47.dll','bin/concrt140.dll','bin/msvcp140_atomic_wait.dll','bin/msvcp140_codecvt_ids.dll')){
            if(Test-Path -LiteralPath (Join-Path $stage $relative)){throw "Unexpected optional deployment file: $relative. Check the CMake deployment options."}
        }
        $bundleDirectory=Join-Path $PSScriptRoot '.native-build/bundle'
        [System.IO.Directory]::CreateDirectory($bundleDirectory) | Out-Null
        $payload=Join-Path $bundleDirectory 'runtime.bin'
        $manifest=Join-Path $bundleDirectory 'manifest.bin'
        & (Join-Path $buildRoot 'Release/polaris_bundle_builder.exe') $stage $payload $manifest
        if($LASTEXITCODE -ne 0){throw 'Single-file runtime encoding failed.'}
        & $cmake -S $sourceRoot -B $buildRoot "-DPOLARIS_BUNDLE_PAYLOAD=$payload" "-DPOLARIS_BUNDLE_MANIFEST=$manifest"
        if($LASTEXITCODE -ne 0){throw 'Single-file configuration failed.'}
        & $cmake --build $buildRoot --config Release --target polaris_single_file @buildOptions
        if($LASTEXITCODE -ne 0){throw 'Single-file EXE build failed.'}
        [System.IO.Directory]::CreateDirectory((Split-Path -Parent $PackageDirectory)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $buildRoot 'Release/Polaris.exe') -Destination ($PackageDirectory+'.exe')
        if($CreateZip){Compress-Archive -LiteralPath $PackageDirectory -DestinationPath ($PackageDirectory+'.zip')}
        Write-Host "EXE: $PackageDirectory.exe"
        if($CreateZip){Write-Host "ZIP: $PackageDirectory.zip"}
    }
}finally{Pop-Location}
