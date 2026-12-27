param([switch]$Cloud)
$ErrorActionPreference = 'Stop'
$variant = if ($Cloud) {'live'} else {'board'}
$flag = if ($Cloud) {'ON'} else {'OFF'}
$build = Join-Path $PSScriptRoot "build/$variant"
cmake -S $PSScriptRoot -B $build -G Ninja "-DLOCAL_CLOUD=$flag"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --build $build --parallel 6
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
