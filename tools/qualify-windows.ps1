param(
    [ValidateSet('Debug', 'Release', 'Sanitized')]
    [string]$Configuration = 'Debug',
    [string]$BuildDirectory
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $BuildDirectory) {
    $BuildDirectory = Join-Path $root "build/windows-$Configuration"
}
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
$junit = Join-Path $BuildDirectory 'results.xml'
function Run([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with $LASTEXITCODE" }
}

$configure = @('-S', $root, '-B', $BuildDirectory, '-G', 'Ninja', '-DBUILD_TESTING=ON')
$tests = @('--test-dir', $BuildDirectory, '--output-on-failure', '--output-junit', $junit, '-j', '3')
if ($Configuration -eq 'Sanitized') {
    # Clang's Windows sanitizer drivers use the dynamic CRT. Locate its import
    # libraries and the SDK manifest tool even outside a Developer PowerShell.
    $resource = (& clang-cl /clang:-print-resource-dir).Trim()
    $rt = Join-Path $resource 'lib/windows'
    $vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $msvc = (Get-Content "$vs/VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt").Trim()
    $sdk = (Get-ItemProperty 'HKLM:/SOFTWARE/Microsoft/Windows Kits/Installed Roots').KitsRoot10
    $um = Get-ChildItem "$sdk/Lib/*/um/x64/kernel32.lib" | Sort-Object { [version]$_.Directory.Parent.Parent.Name } | Select-Object -Last 1
    $sdkVersion = $um.Directory.Parent.Parent.Name
    $env:LIB = "$rt;$vs/VC/Tools/MSVC/$msvc/lib/x64;$($um.DirectoryName);$sdk/Lib/$sdkVersion/ucrt/x64;$env:LIB"
    # Use the Windows toolset's ASan DLL for its host OS interceptors.
    $hostTools = "$vs/VC/Tools/MSVC/$msvc/bin/Hostx64/x64"
    $env:PATH = "$hostTools;$rt;$sdk/bin/$sdkVersion/x64;$env:PATH"
    $san = '/clang:-fsanitize=address,undefined /clang:-fno-sanitize-recover=all'
    $link = 'clang_rt.asan_dynamic-x86_64.lib /wholearchive:clang_rt.asan_dynamic_runtime_thunk-x86_64.lib clang_rt.ubsan_standalone-x86_64.lib /STACK:524288'
    $configure += @('-DCMAKE_BUILD_TYPE=RelWithDebInfo', '-DCMAKE_C_COMPILER=clang-cl',
        '-DCMAKE_CXX_COMPILER=clang-cl', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL',
        "-DCMAKE_C_FLAGS=$san /D_CRT_SECURE_NO_WARNINGS", "-DCMAKE_CXX_FLAGS=$san",
        "-DCMAKE_EXE_LINKER_FLAGS=$link")
    $tests += @('-R', '^evaluator_')
} else {
    $configure += @("-DCMAKE_BUILD_TYPE=$Configuration", '-DCMAKE_C_COMPILER=clang',
                    '-DCMAKE_CXX_COMPILER=clang++')
}
Run cmake $configure
Run cmake @('--build', $BuildDirectory, '--parallel', '4')
Run ctest $tests
$coverage = @("$root/tests/conformance/coverage.py", '--ctest-junit', $junit,
             '--require-pass', '--output', "$BuildDirectory/coverage.tsv")
if ($Configuration -ne 'Sanitized') { $coverage += @('--require-compiler-pass', 'windows') }
Run python $coverage
