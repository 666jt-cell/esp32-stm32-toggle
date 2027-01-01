[CmdletBinding()]
param(
    [string]$ProjectDir = 'D:\code\嵌入式\ESP32project\xiaozhi-esp32-servo',
    [string]$BuildLink = 'D:\xz',
    [string]$IdfPath = 'C:\Espressif\frameworks\esp-idf-v5.5.7',
    [string]$BasePython = '',
    [string]$IdfPython = 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe',
    [string]$Port = '',
    [switch]$Flash
)

$ErrorActionPreference = 'Stop'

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

if (-not $BasePython) {
    $candidate = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python311\python.exe'
    if (Test-Path -LiteralPath $candidate) {
        $BasePython = $candidate
    } else {
        $pyCmd = Get-Command python -ErrorAction SilentlyContinue
        if ($pyCmd) { $BasePython = $pyCmd.Source }
    }
}

if (-not (Test-Path -LiteralPath $ProjectDir)) { throw "工程目录不存在: $ProjectDir" }
if (-not (Test-Path -LiteralPath $IdfPath)) { throw "ESP-IDF 目录不存在: $IdfPath" }
if (-not $BasePython -or -not (Test-Path -LiteralPath $BasePython)) { throw "Python 3.11 不存在，请用 -BasePython 指定: $BasePython" }
if (-not (Test-Path -LiteralPath $IdfPython)) { throw "ESP-IDF venv Python 不存在: $IdfPython" }

# 中文路径兼容：构建必须在 NTFS junction 下进行
if (-not (Test-Path -LiteralPath $BuildLink)) {
    New-Item -ItemType Junction -Path $BuildLink -Target $ProjectDir | Out-Null
}
$link = Get-Item -LiteralPath $BuildLink
$targets = @($link.Target) | ForEach-Object { $_.ToString().TrimEnd('\') }
if (-not ($targets -contains $ProjectDir.TrimEnd('\'))) {
    throw "$BuildLink 已存在，但不是指向 $ProjectDir 的 junction（当前目标: $($targets -join ', ')）。"
}

# 让 activate.py 用 Python 3.11 生成正确 venv 的激活脚本
$env:PATH = "$(Split-Path $BasePython);C:\Windows\System32;C:\Windows;$env:PATH"
# 注意: activate.py 会往 stderr 打提示语，PS5 下 EAP=Stop + 2>&1 会误判为终止错误，这里丢弃 stderr
$prevEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$activateScript = (& $BasePython "$IdfPath\tools\activate.py" --export 2>$null | Select-Object -Last 1)
$ErrorActionPreference = $prevEap
if (-not (Test-Path -LiteralPath $activateScript)) {
    throw "ESP-IDF 激活失败，activate.py 返回: $activateScript"
}

Set-Location -LiteralPath $BuildLink
. $activateScript *> $null

Write-Host 'Building xiaozhi...'
& $IdfPython "$IdfPath\tools\idf.py" build
if ($LASTEXITCODE -ne 0) { throw "idf.py build 失败，退出码 $LASTEXITCODE" }

$appBin = Join-Path $BuildLink 'build\xiaozhi.bin'
if (-not (Test-Path -LiteralPath $appBin)) { throw "未生成 $appBin" }
Write-Host "构建完成: $appBin"

if ($Flash) {
    $com = Resolve-Esp32Port -Requested $Port
    Write-Host "烧录 app 分区 0x20000 到 $com（保留 NVS/WiFi 和 0x800000 语音资源）..."
    & $IdfPython -m esptool --chip esp32s3 -p $com -b 460800 `
        --before default_reset --after hard_reset write_flash `
        --flash_mode dio --flash_freq 80m --flash_size 16MB `
        0x20000 $appBin
    if ($LASTEXITCODE -ne 0) { throw "esptool 烧录失败，退出码 $LASTEXITCODE" }
    Write-Host '烧录完成，Hash 校验见上方输出；可运行 read_boot_log.py 查看启动日志。'
}
