param([ValidateSet('Debug','Release')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
if (Get-Command cmake -ErrorAction SilentlyContinue) {
    cmake -S . -B build
    if ($LASTEXITCODE) { throw 'CMake configure failed' }
    cmake --build build --config $Configuration
    if ($LASTEXITCODE) { throw 'Build failed' }
    ctest --test-dir build -C $Configuration --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed' }
} else {
    $zig = Get-ChildItem "$PSScriptRoot/tools" -Filter zig.exe -Recurse | Select-Object -First 1
    if (!$zig) { throw 'Install Visual Studio C++ + CMake, or extract the Windows Zig 0.14.1 toolchain under tools/.' }
    New-Item -ItemType Directory -Force build,dist | Out-Null
    $common = @('-std=c++17','-O2','-DUNICODE','-D_UNICODE','-DWIN32_LEAN_AND_MEAN','-DNOMINMAX','-Isrc','-Ithird_party','-Ithird_party/pugixml','-Ithird_party/miniz','-Ithird_party/quickjs','-Ithird_party/pdfium/include','-target','x86_64-windows-gnu')
    $nativeSources = @('third_party/miniz/miniz.c','third_party/miniz/miniz_tdef.c','third_party/miniz/miniz_tinfl.c','third_party/miniz/miniz_zip.c','third_party/quickjs/quickjs-amalgam.c')
    $nativeObjects = @()
    foreach ($nativeSource in $nativeSources) {
        $objectPath = 'build/' + [System.IO.Path]::GetFileNameWithoutExtension($nativeSource) + '.o'
        if (!(Test-Path $objectPath) -or (Get-Item $objectPath).LastWriteTimeUtc -lt (Get-Item $nativeSource).LastWriteTimeUtc) {
            & $zig.FullName cc -std=c11 -O2 -Ithird_party/miniz -Ithird_party/quickjs -target x86_64-windows-gnu -c $nativeSource -o $objectPath
            if ($LASTEXITCODE) { throw "Dependency compilation failed: $nativeSource" }
        }
        $nativeObjects += $objectPath
    }
    $coreSources = @('src/core.cpp','src/storage.cpp','src/documents.cpp','src/appearance.cpp','src/prompts.cpp','src/online.cpp','src/pdf.cpp','third_party/pugixml/pugixml.cpp')
    $coreLibs = @('-lshell32','-lwinhttp','-lshlwapi','-lcrypt32','-luser32','-lgdi32','-lcomdlg32','-lole32')
    $headerTime = (Get-ChildItem src/*.h | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc
    $coreObjects = @()
    foreach ($coreSource in $coreSources) {
        $objectPath = 'build/' + [System.IO.Path]::GetFileNameWithoutExtension($coreSource) + '.o'
        if (!(Test-Path $objectPath) -or (Get-Item $objectPath).LastWriteTimeUtc -lt (Get-Item $coreSource).LastWriteTimeUtc -or (Get-Item $objectPath).LastWriteTimeUtc -lt $headerTime) {
            & $zig.FullName c++ @common -c $coreSource -o $objectPath
            if ($LASTEXITCODE) { throw "Core compilation failed: $coreSource" }
        }
        $coreObjects += $objectPath
    }
    & $zig.FullName rc /c65001 /Iassets /fobuild/app.res assets/app.rc
    if ($LASTEXITCODE) { throw 'Resource compilation failed' }
    & $zig.FullName c++ @common src/main.cpp @coreObjects @nativeObjects build/app.res -o dist/YueDu.exe -municode '-Wl,--subsystem,windows' -lcomctl32 -luuid -lsapi @coreLibs
    if ($LASTEXITCODE) { throw 'Build failed' }
    & $zig.FullName c++ @common tests/core_tests.cpp @coreObjects @nativeObjects -o build/core_tests.exe @coreLibs
    if ($LASTEXITCODE) { throw 'Test build failed' }
    & ./build/core_tests.exe
    if ($LASTEXITCODE) { throw 'Tests failed' }
    & $zig.FullName c++ @common tests/richedit_tests.cpp @coreObjects @nativeObjects -o build/richedit_tests.exe @coreLibs
    if ($LASTEXITCODE) { throw 'Rich Edit test build failed' }
    & ./build/richedit_tests.exe
    if ($LASTEXITCODE) { throw 'Rich Edit tests failed' }
    Copy-Item third_party/pdfium/bin/pdfium.dll -Destination dist -Force
    Copy-Item third_party/pdfium/bin/pdfium.dll -Destination build -Force
    & $zig.FullName c++ @common tests/features_tests.cpp @coreObjects @nativeObjects -o build/features_tests.exe @coreLibs
    if ($LASTEXITCODE) { throw 'Feature test build failed' }
    if (Get-Command node -ErrorAction SilentlyContinue) {
        node tests/network_fixture.mjs build/features_tests.exe
    } else {
        & ./build/features_tests.exe
    }
    if ($LASTEXITCODE) { throw 'Feature tests failed' }
    & $zig.FullName c++ @common tests/window_tests.cpp @coreObjects @nativeObjects build/app.res -o build/window_tests.exe -lcomctl32 -luuid -lsapi @coreLibs
    if ($LASTEXITCODE) { throw 'Window test build failed' }
    if (Get-Command node -ErrorAction SilentlyContinue) { node tests/network_fixture.mjs build/window_tests.exe } else { & ./build/window_tests.exe }
    if ($LASTEXITCODE) { throw 'Window tests failed' }
    New-Item -ItemType Directory -Force dist/licenses/pdfium | Out-Null
    Copy-Item third_party/pdfium/licenses/* dist/licenses/pdfium -Recurse -Force
    Copy-Item third_party/pdfium/LICENSE dist/licenses/pdfium/LICENSE -Force
    Copy-Item third_party/json.LICENSE dist/licenses/json.txt -Force
    Copy-Item third_party/miniz/LICENSE dist/licenses/miniz.txt -Force
    Copy-Item third_party/pugixml/LICENSE.md dist/licenses/pugixml.txt -Force
    Copy-Item third_party/quickjs/LICENSE dist/licenses/quickjs.txt -Force
    Copy-Item assets/legado-LICENSE.txt dist/licenses/legado-icon.txt -Force
    Copy-Item README.md,THIRD_PARTY_NOTICES.md,VALIDATION.md,LICENSE -Destination dist
    Copy-Item third_party/json.LICENSE dist/LICENSE-json.txt
    New-Item -ItemType Directory -Force dist/samples | Out-Null
    Copy-Item samples/* dist/samples -Force
    Write-Host 'Built dist/YueDu.exe; all tests passed.'
}
