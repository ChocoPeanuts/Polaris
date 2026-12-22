param(
    [ValidateSet('Debug','Release','RelWithDebInfo')][string]$Configuration='Release',
    [ValidateSet('Build','Rebuild','Clean')][string]$Action='Build',
    # Makes the package of this version, e.g. v0.0.1, as a release or a development version (-Kind).
    [ValidatePattern('^v?(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$')][string]$Version,
    [ValidateSet('release','dev')][string]$Kind,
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
    if(!$Kind){throw 'Packaging requires -Kind release or -Kind dev.'}
    $packageVersion=$Version.TrimStart('v')
    if(!$OutputDirectory){$OutputDirectory=Join-Path (Split-Path -Parent $PSScriptRoot) 'outputs'}
    $OutputDirectory=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
    $zip=Join-Path $OutputDirectory "Polaris-v$packageVersion-Windows-x64.zip"
    # A version number names one package for good.
    if(Test-Path -LiteralPath $zip){throw "v$packageVersion already exists: $zip"}
    if((Get-Command git -ErrorAction SilentlyContinue) -and (& git -C $PSScriptRoot tag --list "v$packageVersion")){throw "v$packageVersion is already tagged in Git. Choose a new number."}
}
# An update of Visual Studio removes the compiler folder that CMake recorded: the next configuration fails once, and the
# paths of the C++ runtime and the linker stay wrong. Records of folders that no longer exist are dropped, so CMake finds the new ones.
$staleOptions=@()
$cache=Join-Path $buildRoot 'CMakeCache.txt'
if(Test-Path -LiteralPath $cache){
    foreach($line in Get-Content -LiteralPath $cache -Encoding UTF8){
        if($line -match '^([^/#][^:=]*):[^=]*=(.+/VC/(?:Tools|Redist)/MSVC/[^/;]+)' -and !(Test-Path -LiteralPath $Matches[2])){$staleOptions+=@('-U',$Matches[1])}
    }
    foreach($file in Get-ChildItem -Path (Join-Path $buildRoot 'CMakeFiles/*/CMake*Compiler.cmake') -ErrorAction SilentlyContinue){
        $compiler=[regex]::Match((Get-Content -LiteralPath $file.FullName -Raw -Encoding UTF8),'set\(CMAKE_\w+_COMPILER "([^"]+)"\)')
        if($compiler.Success -and !(Test-Path -LiteralPath $compiler.Groups[1].Value)){Remove-Item -LiteralPath $file.FullName}
    }
}
$targets=@('polaris_desktop')
if($Version){$targets+=@('polaris_launcher')}
Push-Location -LiteralPath $sourceRoot
try{
    & $cmake --preset desktop-windows @staleOptions "-DPOLARIS_PACKAGE_VERSION=$packageVersion"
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
        # package.json lists every file with its size and SHA-256; Polaris.exe and the update check them.
        $stage=Join-Path $PSScriptRoot '.native-build/package'
        if(Test-Path -LiteralPath $stage){Remove-Item -LiteralPath $stage -Recurse -Force}
        $app=Join-Path $stage 'app'
        & $cmake --install $buildRoot --config Release --prefix $app
        if($LASTEXITCODE -ne 0){throw 'Deployment failed; no package was created.'}
        # dev\ makes a development version: removing it from a copy makes the same build a release.
        if($Kind -eq 'dev'){
            New-Item -ItemType Directory -Path (Join-Path $app 'dev') | Out-Null
            Copy-Item -LiteralPath (Join-Path $sourceRoot 'Launcher/dev_README.txt') -Destination (Join-Path $app 'dev/README.txt')
            Copy-Item -LiteralPath (Join-Path $sourceRoot 'Launcher/debugParameters') -Destination (Join-Path $app 'dev/debugParameters') -Recurse
        }
        # A version holds only what runs: polaris.dll, its DLLs, Qt plugin folders, data and LICENSES.txt.
        $top=@('polaris.dll','Qt6Core.dll','Qt6Gui.dll','Qt6Network.dll','Qt6Widgets.dll','msvcp140.dll','msvcp140_1.dll','msvcp140_2.dll','vcruntime140.dll','vcruntime140_1.dll','platforms','tls','data','LICENSES.txt')
        if($Kind -eq 'dev'){$top+=@('dev')}
        $expected=@{''=$top;'platforms'=@('qwindows.dll');'tls'=@('qschannelbackend.dll')}
        foreach($folder in $expected.Keys){
            $found=@(Get-ChildItem -LiteralPath (Join-Path $app $folder) -Force | ForEach-Object Name | Sort-Object)
            $difference=@(Compare-Object ($expected[$folder] | Sort-Object) $found | ForEach-Object{"$($_.InputObject) ($(if($_.SideIndicator -eq '=>'){'unexpected'}else{'missing'}))"})
            if($difference){throw "Package folder app/$folder differs: $($difference -join ', '). Check the CMake deployment."}
        }
        foreach($relative in @('data/settings_schema.json','data/application_schema.json','data/jp.json','data/en.json')){
            if(!(Test-Path -LiteralPath (Join-Path $app $relative) -PathType Leaf)){throw "Missing package file: $relative"}
        }
        Copy-Item -LiteralPath (Join-Path $buildRoot 'Release/Polaris.exe') -Destination (Join-Path $stage 'Polaris.exe')
        $revision=[regex]::Match((Get-Content -LiteralPath (Join-Path $sourceRoot 'Launcher/package.hpp') -Raw),'launcher_revision=(\d+)')
        $interface=[regex]::Match((Get-Content -LiteralPath (Join-Path $sourceRoot 'Launcher/host.hpp') -Raw),'host_interface=(\d+)')
        if(!$revision.Success -or !$interface.Success){throw 'Cannot read the launcher revision or the host interface.'}
        $files=@(Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName | ForEach-Object{[ordered]@{path=$_.FullName.Substring($stage.Length+1).Replace('\','/');size=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()}})
        $manifest=[ordered]@{format='polaris.package/2';version="v$packageVersion";kind=$Kind;launcher=[int]$revision.Groups[1].Value;interface=[int]$interface.Groups[1].Value;files=$files}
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
