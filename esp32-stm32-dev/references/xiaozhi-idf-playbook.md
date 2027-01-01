# 小智 ESP-IDF 固件编译烧录手册

## 1. 项目与本机环境

- 工程：`D:\code\嵌入式\ESP32project\xiaozhi-esp32-servo`（小智 v2.4.2，板型 `bread-compact-wifi`，ESP-IDF 5.5.7）
- 自定义文件：
  - `main\boards\bread-compact-wifi\config.h`：UART1 引脚 17/18、状态灯 GPIO21
  - `main\boards\bread-compact-wifi\servo_controller.h`：UART1 收发行程、LED 状态机、MCP 工具、GPIO0 队列任务
  - `main\boards\bread-compact-wifi\compact_wifi_board.cc`：`InitializeTools()` 创建控制器、GPIO0 单击回调
- 构建入口：`D:\xz`（NTFS junction → 上述中文路径工程）。已配置的 `build/` 与 `build.ninja` 在该 junction 下；不要在中文路径下直接新建构建目录。
- 若 junction 丢失，重建：
  `New-Item -ItemType Junction -Path 'D:\xz' -Target 'D:\code\嵌入式\ESP32project\xiaozhi-esp32-servo'`

## 2. 环境激活（本机关键坑）

PATH 中的默认 `python` 不是 3.11，直接跑 `export.ps1` 会找不存在的 `idf5.5_py3.13_env` 失败；即使勉强激活，`idf.py` 函数也可能调用到错误 Python 报 `No module named 'click'`。可靠做法是：

```powershell
$pyDir = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python311'
$py = Join-Path $pyDir 'python.exe'
$env:PATH = "$pyDir;C:\Windows\System32;C:\Windows;" + $env:PATH
$script = & $py 'C:\Espressif\frameworks\esp-idf-v5.5.7\tools\activate.py' --export 2>&1 | Select-Object -Last 1
Set-Location 'D:\xz'
. $script *> $null
& 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' `
  'C:\Espressif\frameworks\esp-idf-v5.5.7\tools\idf.py' build
```

脚本 `scripts\build_flash_xiaozhi.ps1` 已封装以上步骤，优先用它。

## 3. 编译产物与烧录

- 编译产物：`D:\xz\build\xiaozhi.bin`（约 2.6MB，app 分区 0x3f0000，剩余约 36%）。最近一次成功大小 `0x288590`。
- **日常只烧 app 分区**（保留 NVS、WiFi 配置、0x800000 语音资源）：

```powershell
& 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' -m esptool `
  --chip esp32s3 -p COM3 -b 460800 `
  --before default_reset --after hard_reset write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB `
  0x20000 'D:\xz\build\xiaozhi.bin'
```

- 分区布局（仅供恢复参考）：
  - `0x0` bootloader
  - `0x8000` partition table
  - `0x9000` NVS（WiFi/设备配置，app-only 烧录不会碰）
  - `0xd000` ota_data
  - `0x20000` app（xiaozhi.bin）
  - `0x800000` generated_assets.bin（语音模型/资源）
- 只有换分区表、语音资源或恢复整机时才用 `idf.py flash` / `@flash_args`，并先确认 NVS 已被保留或已备份（`esptool read_flash 0x9000 0x4000 nvs.bin`）。

## 4. 启动日志验证

烧录后 COM3 回到 115200 控制台。可用 `scripts\read_boot_log.py` 复位并抓 5–8 秒日志（使用 IDF venv 的 Python）：

```powershell
& 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' `
  'D:\code\嵌入式\ESP32project\esp32_stm32_toggle\esp32-stm32-dev\scripts\read_boot_log.py' -p COM3 -s 6
```

重点看：

- `MCP: Add tool: self.servo.rotate`
- `MCP: Add tool: self.servo.reset`
- `MCP: Add tool: self.servo.emergency_stop`
- `MCP: Add tool: self.servo.release_stop`
- `Board: UUID=... SKU=bread-compact-wifi`
- 无 `Guru Meditation` / `backtrace` / 反复重启。

`E (248) lcd_panel.ssd1306 ... Failed to initialize display` 是没接 OLED 时的常见报错，小智会自动回退到 `NoDisplay`，不影响舵机、Wi-Fi 和语音；不要为此回退代码。

## 5. 代码修改注意

- `servo_controller.h` 构造函数里 `InitializeStatusLed()` 把 GPIO21 配成输出并拉低；UART1 驱动 256 字节 RX 缓冲，RX 任务持续按 `\r`/`\n` 切行。
- `SendAndWaitAck()` 通过 `cmd_mutex_` 串行化命令，用 `line_queue_` 与 RX 任务同步；`is_release_cmd` 判断必须和实际发送字符串一致（现在带 `@` 前缀的 `@RELEASE_STOP\r\n`）。
- `HandleLine()` 只在非急停时接受 `DJ_ON_OK`/`DJ_OFF_OK`/`ERROR_COMMAND` 更新灯效；`EMERGENCY_STOP` 优先级最高。
- GPIO0 不要额外 `gpio_config`；`compact_wifi_board.cc` 里 `InitializeButtons()` 先于 `InitializeTools()`，回调里用 `servo_controller_` 成员指针并判空。
- 每次增量编译通常只重编 `compact_wifi_board.cc` 并重新链接，约几十秒；若触发全量重建，确认 `sdkconfig` 中 16MB、OPI PSRAM、`partitions/v2/16m.csv` 未被改动。
