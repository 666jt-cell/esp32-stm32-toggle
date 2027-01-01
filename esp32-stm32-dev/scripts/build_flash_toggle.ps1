[CmdletBinding()]
param(
    [string]$SketchDir = '',
    [string]$ArduinoCli = '',
    [string]$Port = '',
    [string]$OutDir = '',
    [switch]$Upload
)

$ErrorActionPreference = 'Stop'

# arduino-cli 的工具链在 pwsh 下需要 cmd.exe 在 PATH 中
$env:PATH = "C:\Windows\System32;C:\Windows;$env:PATH"

if (-not $SketchDir) {
    $SketchDir = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
}

if (-not $ArduinoCli) {
    $candidates = @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'),
        'C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
    )
    $ArduinoCli = $candidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $ArduinoCli) {
        $cmd = Get-Command arduino-cli -ErrorAction SilentlyContinue
        if ($cmd) { $ArduinoCli = $cmd.Source }
    }
}
$cli = $ArduinoCli
$fqbn = 'esp32:esp32:esp32s3:FlashSize=16M,FlashMode=dio,CDCOnBoot=default,PSRAM=disabled'

if (-not $cli -or -not (Test-Path -LiteralPath $cli)) { throw "未找到 arduino-cli，请用 -ArduinoCli 指定 arduino-cli.exe 路径（当前: $cli）" }
if (-not (Test-Path -LiteralPath $SketchDir)) { throw "sketch 目录不存在: $SketchDir" }
if (-not $OutDir) { $OutDir = Join-Path $env:TEMP 'esp32_stm32_toggle_build' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function Resolve-Esp32Port {
    param([string]$Requested)
    if ($Requested) { return $Requested }
    $devices = Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match 'COM\d+' }
    if (-not $devices) {
        throw '未找到任何 COM 口：确认 ESP32 已插 USB、CH340 驱动正常，且没有被其他程序占用。'
    }
    $preferred = $devices | Where-Object { $_.Name -match 'CH340' } | Select-Object -First 1
    $picked = if ($preferred) { $preferred } else { $devices | Select-Object -First 1 }
    if ($picked.Name -match '(COM\d+)') {
        Write-Host "使用串口: $($picked.Name)"
        return $Matches[1]
    }
    throw "无法从设备名解析 COM 口: $($picked.Name)"
}

Write-Host 'Compiling esp32_stm32_toggle...'
& $cli compile --fqbn $fqbn --output-dir $OutDir $SketchDir
if ($LASTEXITCODE -ne 0) { throw "arduino-cli compile 失败，退出码 $LASTEXITCODE" }
Write-Host "编译完成，产物目录: $OutDir"

if ($Upload) {
    $com = Resolve-Esp32Port -Requested $Port
    Write-Host "烧录到 $com ... 提示: 如果 STM32 PA9 接在 UART0 RX 上，先拔掉该线再烧。"
    & $cli upload -p $com --fqbn $fqbn --input-dir $OutDir
    if ($LASTEXITCODE -ne 0) { throw "arduino-cli upload 失败，退出码 $LASTEXITCODE" }
    Write-Host '烧录完成。'
}
