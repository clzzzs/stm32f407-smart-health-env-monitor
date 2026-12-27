$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root 'build/host'
[void][System.IO.Directory]::CreateDirectory($out)
$exe = Join-Path $out 'test_monitor.exe'
$src = @('alg_filter','alg_ppg','drv_max30102','drv_dht20','drv_bh1750','firewater') | ForEach-Object {Join-Path $root "App/Src/$_.c"}
gcc -std=c11 -Wall -Wextra -Werror -O2 "-I$root/App/Inc" "$PSScriptRoot/test_monitor.c" @src -o $exe -lm
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
& $exe
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
$packetTest = Join-Path $out 'test_protocol.exe'
gcc -std=c11 -Wall -Wextra -Werror -O2 "-I$root/App/Inc" "$PSScriptRoot/test_protocol.c" "$root/App/Src/protocol.c" -o $packetTest
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
& $packetTest
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
$rxTest = Join-Path $out 'test_rx.exe'
gcc -std=c11 -Wall -Wextra -Wno-unused-variable -Werror -O2 "-I$root/App/Inc" "$PSScriptRoot/test_rx.c" -o $rxTest
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
& $rxTest
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
$testControl = Join-Path $out 'test_control.exe'
gcc -std=c11 -O2 "-I$PSScriptRoot/control" "-I$root/App/Inc" "$PSScriptRoot/control/test_control.c" "$root/App/Src/control.c" -o $testControl
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
& $testControl
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
$testKeys = Join-Path $out 'test_keys.exe'
gcc -std=c11 -Wall -O2 "-I$PSScriptRoot/keys" "-I$root/App/Inc" "$PSScriptRoot/keys/test_keys.c" "$root/App/Src/key.c" "$root/App/Src/ui_oled.c" "$root/App/Src/control.c" -o $testKeys
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
& $testKeys
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}

$hrTest = Join-Path $out 'test_rate.exe'
gcc -std=c11 -Wall -Wextra -Werror -O2 "-I$root/App/Inc" "$PSScriptRoot/test_rate.c" "$root/App/Src/alg_ppg.c" "$root/App/Src/alg_filter.c" -o $hrTest -lm
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
& $hrTest
if ($LASTEXITCODE -ne 0) {exit $LASTEXITCODE}
