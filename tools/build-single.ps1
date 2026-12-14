# MSYS2 MinGW64, Ninja and qt6-static. Keep the build tree separate from shared Qt.
param([Parameter(Mandatory)][string]$QtRoot,[Parameter(Mandatory)][string]$Build)
$ErrorActionPreference = 'Stop'
$release=[IO.Path]::GetFullPath("$PSScriptRoot/../build")
if ([IO.Path]::GetFullPath($Build).TrimEnd('\','/') -eq $release) {
    throw 'Use a separate CMake build directory. build/ is reserved for the portable release.'
}
$QtRoot=(Resolve-Path $QtRoot).Path.Replace('\','/')
if (!(Test-Path "$QtRoot/lib/libQt6Core.a")) { throw 'Qt static library missing' }
cmake -S "$PSScriptRoot/.." -B $Build -G Ninja "-DCMAKE_PREFIX_PATH=$QtRoot" "-DQt6_DIR=$QtRoot/lib/cmake/Qt6" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_EXE_LINKER_FLAGS=-static -static-libgcc -static-libstdc++ -s" -DBUILD_TESTING=OFF
if ($LASTEXITCODE) { throw 'CMake configure failed' }
Push-Location $Build
try {
    cmake --build . --parallel 5
    if ($LASTEXITCODE) { throw 'Build failed' }
    # Qt's imported targets can still name MSYS2 import libraries explicitly.
    # Replace those paths for this target only and resolve cyclic font dependencies.
    $rule=(Select-String -Path build.ninja -Pattern '^build fomtmap.exe:').Line
    $objects=$rule.Split('|')[0] -replace '^.*?Release ',''
    $libs=(Select-String -Path build.ninja -Pattern '^  LINK_LIBRARIES = ' | Select-Object -Last 1).Line.Split('=',2)[1]
    if (!$objects.Contains('main.cpp.obj') -or !$libs.Contains('libqwindows.a')) { throw 'Unexpected Ninja link rule' }
    $fonts=pkg-config --static --libs freetype2 harfbuzz
    if ($LASTEXITCODE) { throw 'Static font libraries missing' }
    $response=$objects+' -Wl,--start-group '+($libs -replace '\.dll\.a','.a')+' '+$fonts+' -liconv -Wl,--end-group'
    Set-Content -Path single.rsp -Encoding utf8NoBOM -Value $response
    New-Item -ItemType Directory -Force -Path single | Out-Null
    g++ -static -s -mwindows '-Wl,--gc-sections' '@single.rsp' -o single/fomtmap.exe
    if ($LASTEXITCODE) { throw 'Static link failed' }
    New-Item -ItemType Directory -Force -Path single/language | Out-Null
    New-Item -ItemType Directory -Force -Path "$release/language" | Out-Null
    Copy-Item -LiteralPath single/fomtmap.exe -Destination "$release/fomtmap.exe"
    foreach ($catalog in Get-ChildItem -Path "$PSScriptRoot/../language/*.*.json" -File) {
        $target=Join-Path "$release/language" $catalog.Name
        $previous=Join-Path 'single/language' $catalog.Name
        # Keep locally edited catalogs and all additional player languages.
        if (!(Test-Path -LiteralPath $target) -or
            ((Test-Path -LiteralPath $previous) -and
             (Get-FileHash -LiteralPath $target).Hash -eq (Get-FileHash -LiteralPath $previous).Hash)) {
            Copy-Item -LiteralPath $catalog.FullName -Destination $target
        } elseif ((Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $catalog.FullName).Hash) {
            Write-Warning "Keeping modified language file: $target"
        }
        Copy-Item -LiteralPath $catalog.FullName -Destination $previous
    }
    Get-Item "$release/fomtmap.exe"
} finally { Pop-Location }
