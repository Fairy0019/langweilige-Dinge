param(
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Release',
    [ValidateSet('all', '01', '02', '03')]
    [string]$Task = 'all',
    [switch]$Run,
    [switch]$Plan
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

function Find-CMake {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $install = & $vswhere -latest -products * -property installationPath | Select-Object -First 1
        if ($install) {
            $candidate = Join-Path $install 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }

    $fallbacks = @(
        'C:\游戏制作\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    )
    foreach ($candidate in $fallbacks) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    throw 'cmake not found. Install CMake or the Visual Studio CMake component.'
}

if ($Task -eq '01') {
    $moduleScript = Join-Path $root 'modules\01-prefix\build.ps1'
    $scriptArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $moduleScript, '-Config', $Config)
    if ($Run) { $scriptArgs += '-Run' }
    if ($Plan) { $scriptArgs += '-Plan' }
    & powershell @scriptArgs
    exit $LASTEXITCODE
}

if ($Task -eq '02') {
    $moduleScript = Join-Path $root 'modules\02-packet-runner\build.ps1'
    $scriptArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $moduleScript, '-Config', $Config)
    & powershell @scriptArgs
    exit $LASTEXITCODE
}

if ($Task -eq '03') {
    Write-Host 'Task 03 (Rooted) is planned and has no build targets yet.'
    Write-Host 'See modules\03-rooted\README.md and ROADMAP.md.'
    exit 0
}

$cmake = Find-CMake
$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
$build = Join-Path $root 'build'

Write-Host "Repository build (all tasks) — using cmake: $cmake"
& $cmake -S $root -B $build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $cmake --build $build --config $Config
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $ctest --test-dir $build -C $Config --output-on-failure
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Run) {
    $exe = Join-Path $build "modules\01-prefix\$Config\prefix_sim.exe"
    & $exe --show
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

if ($Plan) {
    $exe = Join-Path $build "modules\01-prefix\$Config\prefix_plan.exe"
    & $exe --auto
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
