param(
    [ValidateSet('Debug','Release','RelWithDebInfo')][string]$Configuration='Release',
    [ValidateSet('Build','Rebuild','Clean')][string]$Action='Build',
    # Makes the package of this version, e.g. v0.0.0 (release) or v0.1.1 (developer).
    [ValidatePattern('^v?(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$')][string]$Version,
    [string]$OutputDirectory,
    [ValidateRange(1,16)][int]$Jobs=1
)
$ErrorActionPreference='Stop'
$sourceRoot=Join-Path $PSScriptRoot 'Polaris'
$buildRoot=Join-Path $PSScriptRoot '.native-build/desktop'
$cmake=Join-Path $PSScriptRoot '.native-build/deps/cmake/data/bin/cmake.exe'
$buildOptions=@('--parallel',"$Jobs",'--','/nr:false')
if(!(Test-Path -LiteralPath $cmake)){throw 'Native CMake is missing.'}
$packageVersion=''
if($Version){
    if($Configuration -ne 'Release' -or $Action -eq 'Clean'){throw 'Packaging requires a Release Build or Rebuild.'}
    $packageVersion=$Version.TrimStart('v')
    if(!$OutputDirectory){$OutputDirectory=Join-Path (Split-Path -Parent $PSScriptRoot) 'outputs'}
    $OutputDirectory=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
    $zip=Join-Path $OutputDirectory "Polaris-v$packageVersion-Windows-x64.zip"
    # A version number names one package for good.
    if(Test-Path -LiteralPath $zip){throw "v$packageVersion already exists: $zip"}
    if((Get-Command git -ErrorAction SilentlyContinue) -and (& git -C $PSScriptRoot tag --list "v$packageVersion")){throw "v$packageVersion is already tagged in Git. Choose a new number."}
}
$targets=@('polaris_desktop')
if($Version){$targets+=@('polaris_native','polaris_launcher')}
Push-Location -LiteralPath $sourceRoot
try{
    & $cmake --preset desktop-windows "-DPOLARIS_PACKAGE_VERSION=$packageVersion"
    if($LASTEXITCODE -ne 0){throw 'CMake configuration failed.'}
    if($Action -eq 'Clean'){
        & $cmake --build $buildRoot --config $Configuration --target clean @buildOptions
    }elseif($Action -eq 'Rebuild'){
        & $cmake --build $buildRoot --config $Configuration --target @targets --clean-first @buildOptions
    }else{
        & $cmake --build $buildRoot --config $Configuration --target @targets @buildOptions
    }
    if($LASTEXITCODE -ne 0){throw "C++ $Action failed."}
    if($Version){
        # package.json lists every file with its size and SHA-256; the launcher and the update check them.
        $stage=Join-Path $PSScriptRoot '.native-build/package'
        if(Test-Path -LiteralPath $stage){Remove-Item -LiteralPath $stage -Recurse -Force}
        $app=Join-Path $stage 'app'
        & $cmake --install $buildRoot --config Release --prefix $app
        if($LASTEXITCODE -ne 0){throw 'Deployment failed; no package was created.'}
        foreach($relative in @('bin/polaris_desktop.exe','bin/polaris_native.exe','bin/Qt6Core.dll','bin/Qt6Gui.dll','bin/Qt6Widgets.dll','bin/Qt6Network.dll','bin/vcruntime140.dll','bin/msvcp140.dll','plugins/platforms/qwindows.dll','bin/data/settings_schema.json','bin/data/application_schema.json','bin/data/jp.json','bin/data/en.json','README.md','Polaris_Technical_Specification.md','share/licenses/Qt/Qt_LICENSES.txt')){
            if(!(Test-Path -LiteralPath (Join-Path $app $relative) -PathType Leaf)){throw "Missing package file: $relative"}
        }
        foreach($relative in @('bin/vc_redist.x64.exe','bin/dxcompiler.dll','bin/dxil.dll','bin/d3dcompiler_47.dll','bin/concrt140.dll','bin/msvcp140_atomic_wait.dll','bin/msvcp140_codecvt_ids.dll')){
            if(Test-Path -LiteralPath (Join-Path $app $relative)){throw "Unexpected optional deployment file: $relative. Check the CMake deployment options."}
        }
        Copy-Item -LiteralPath (Join-Path $buildRoot 'Release/Polaris.exe') -Destination (Join-Path $stage 'Polaris.exe')
        $revision=[regex]::Match((Get-Content -LiteralPath (Join-Path $sourceRoot 'Launcher/package.hpp') -Raw),'launcher_revision=(\d+)')
        if(!$revision.Success){throw 'Cannot read the launcher revision.'}
        $files=@(Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName | ForEach-Object{[ordered]@{path=$_.FullName.Substring($stage.Length+1).Replace('\','/');size=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()}})
        $manifest=[ordered]@{format='polaris.package/1';version="v$packageVersion";launcher=[int]$revision.Groups[1].Value;files=$files}
        [System.IO.File]::WriteAllText((Join-Path $stage 'package.json'),($manifest|ConvertTo-Json -Depth 4),(New-Object System.Text.UTF8Encoding $false))
        [System.IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
        Push-Location -LiteralPath $stage
        try{& $cmake -E tar cf "$zip.tmp" --format=zip package.json Polaris.exe app;if($LASTEXITCODE -ne 0){throw 'ZIP creation failed.'}}finally{Pop-Location}
        Move-Item -LiteralPath "$zip.tmp" -Destination $zip
        Write-Host "ZIP: $zip"
    }
}finally{
    # Ordinary builds keep the development version.
    if($Version){& $cmake --preset desktop-windows "-DPOLARIS_PACKAGE_VERSION=" | Out-Null}
    Pop-Location
}
