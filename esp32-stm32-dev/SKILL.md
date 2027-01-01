---
name: esp32-stm32-dev
description: ESP32-S3-N16R8（小智面包板）+ STM32F103 项目的开发、编译、烧录与联调经验。覆盖 Arduino esp32_stm32_toggle 与 ESP-IDF xiaozhi-esp32-servo 两条路线：COM3/CH340 识别、ESP-IDF 5.5.7 Python 3.11 环境激活、D:\xz 中文路径 junction 构建、小智增量编译与 app 分区烧录（保留 NVS/WiFi）、启动日志抓取、UART1(GPIO17/18) 舵机协议、GPIO21 状态灯、GPIO0 急停切换与排障。触发词：ESP32、ESP32-S3、N16R8、小智、bread-compact-wifi、xiaozhi-esp32-servo、esp32_stm32_toggle、STM32、COM3、CH340、esptool、idf.py、arduino-cli、烧录、no sync reply、舵机、急停、GPIO21、GPIO0。
---

# ESP32-S3 + STM32 开发编译烧录

## 路线选择

| 目标 | 工程目录 | 工具链 |
|---|---|---|
| 独立按键 + 串口控制舵机测试 | `D:\code\嵌入式\ESP32project\esp32_stm32_toggle` | Arduino CLI，`esp32:esp32 2.0.7` |
| 小智语音控制舵机固件 | `D:\code\嵌入式\ESP32project\xiaozhi-esp32-servo`（构建入口 `D:\xz`） | ESP-IDF 5.5.7 |
| STM32F103 对端 | `D:\code\嵌入式\stm32标准库project\工程项目\STM32与ESP32通信控制舵机` | Keil 标准库工程 |

按需加载参考：

- `references/hardware-protocol.md`：引脚占用、UART 协议、GPIO21 灯效、GPIO0 急停切换、STM32 端急停要点。
- `references/xiaozhi-idf-playbook.md`：小智固件环境、构建、app 分区烧录、NVS 保留、启动日志验证。
- `references/troubleshooting.md`：端口、Python、中文路径、烧录、编译报错速查。

## 环境基线

- 模组：ESP32-S3-N16R8，16MB Flash + 8MB Octal PSRAM；本机 CH340 串口通常为 `COM3`，日志波特率 115200。
- Arduino CLI：`$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`（脚本会自动查找，也支持 `-ArduinoCli` 指定）；core `esp32:esp32 2.0.7`。
- 独立测试 sketch 的 FQBN（不要开 `CDCOnBoot=cdc`，否则 `Serial` 不再是 UART0，STM32 收不到）：
  `esp32:esp32:esp32s3:FlashSize=16M,FlashMode=dio,CDCOnBoot=default,PSRAM=disabled`
- ESP-IDF：`C:\Espressif\frameworks\esp-idf-v5.5.7`；必须使用虚拟环境 `C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe`。
- 激活用基础 Python：`$env:LOCALAPPDATA\Programs\Python\Python311\python.exe`（系统 PATH 默认 python 可能不是它，可用 `-BasePython` 指定）。
- 中文工程目录构建入口：`D:\xz`，是指向 `xiaozhi-esp32-servo` 的 NTFS junction。
- 小智输出：`D:\xz\build\xiaozhi.bin`。

## 固定规则

1. 动手前先查串口，不要假设 COM 号存在：
   `Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match 'COM\d+' } | Select-Object Name, Status`
2. **小智固件只刷 app 分区 `0x20000`**，保留 NVS（WiFi 配置）和 `0x800000` 的语音资源；只有用户明确要求重置设备时才整片烧录。
3. 小智 `UART0`（GPIO43/44，CH340）是控制台/日志，和 STM32 通信走 `UART1`（GPIO17 TX→PA10，GPIO18 RX←PA9，9600 8N1，共地）；不要把调试打印放到 UART1。
4. ESP32→STM32 的每条指令都必须带 `@` 包头和 `\r\n` 结尾，例如 `@DJ_ON\r\n`、`@EMERGENCY_STOP\r\n`、`@RELEASE_STOP\r\n`；STM32→ESP32 的回传不带 `@`。漏掉 `@` 时 STM32 的 `Serial.c` 状态机完全不会收帧。
5. 修改 `servo_controller.h` 或 `compact_wifi_board.cc` 时保留小智原有语音、Wi-Fi、音频、显示初始化和 MCP 注册；只改舵机相关部分。
6. 烧完必须看启动日志确认：`MCP: Add tool: self.servo.*` 已出现且无重启/backtrace。`Failed to initialize display` 在没有接 SSD1306 时可忽略。

## 流程 A：小智 ESP-IDF 固件

1. 确认 `D:\xz` junction 存在且指向 `xiaozhi-esp32-servo`。
2. 修改 `main\boards\bread-compact-wifi\config.h`、`servo_controller.h` 或 `compact_wifi_board.cc`。
3. 编译（脚本会处理 Python 3.11 激活和 venv 直调，避免 `No module named 'click'`）：

```powershell
# 在仓库根目录执行（默认 ProjectDir 可在脚本参数中修改或用 -ProjectDir 指定）
& '.\esp32-stm32-dev\scripts\build_flash_xiaozhi.ps1'

# 指定小智工程目录
& '.\esp32-stm32-dev\scripts\build_flash_xiaozhi.ps1' -ProjectDir 'D:\path\to\xiaozhi-esp32-servo'
```

4. 编译通过且 COM 口出现后烧 app 分区（脚本自动找 CH340 的 COM 口）：

```powershell
# 在仓库根目录执行
& '.\esp32-stm32-dev\scripts\build_flash_xiaozhi.ps1' -Flash
```

指定端口用 `-Port COM3`。不要直接跑 `idf.py flash` 或 `@flash_args`，那是整片/多分区烧录，不是这里需要的默认路径。
5. 必要时复位抓启动日志：`scripts\read_boot_log.py`（用 IDF venv 的 Python 运行）。

完整参数、手动命令和分区说明见 `references/xiaozhi-idf-playbook.md`。

## 流程 B：Arduino 独立测试固件

```powershell
# 只编译（SketchDir 默认自动定位到本仓库根目录）
& '.\esp32-stm32-dev\scripts\build_flash_toggle.ps1'

# 编译并烧录（自动找 CH340 COM 口，也可加 -Port COM3）
& '.\esp32-stm32-dev\scripts\build_flash_toggle.ps1' -Upload
```

注意：

- 脚本先补 `C:\Windows\System32` 到 PATH，否则 `arduino-cli` 会报 `exec: "cmd": executable file not found in %PATH%`。
- 用 CH340（COM3）烧录这个 sketch 时，如果 STM32 的 PA9 接在 ESP32 的 UART0 RX（GPIO44）上，先拔掉这根线再烧，避免 `no sync reply`；烧完再接回。
- 该 sketch 的 `Serial` 就是 UART0（GPIO43 TX / GPIO44 RX），不是 USB CDC。
- 该 sketch 已实现完整协议：短按 GPIO0 翻转 `DJ_ON`/`DJ_OFF`，长按 1s 急停/解除急停（急停期间短按被拒绝），GPIO21 灯效与 `hardware-protocol.md` 第 3 节一致，0.1s 超时最多重发 5 次。

## 修改后验证清单

- [ ] 小智编译成功（`xiaozhi.bin` 生成）且没有改动无关板级代码。
- [ ] 烧录日志 `Hash of data verified.`，COM3 未被占用。
- [ ] 启动日志出现 `MCP: Add tool: self.servo.rotate/reset/emergency_stop/release_stop`（按实际注册工具核对）。
- [ ] 短按 GPIO0：`DJ_ON`/`DJ_OFF` 翻转（发 `@DJ_ON\r\n` / `@DJ_OFF\r\n`，0.1s×5 重发），急停期间短按被忽略。
- [ ] 长按 GPIO0 1s：发 `@EMERGENCY_STOP\r\n`，GPIO21 常亮；再长按 1s：发 `@RELEASE_STOP\r\n`，收到 `RELEASE_STOP_OK\r\n` 后熄灭，同时 STM32 自动回 0° 安全位，ESP32 的 `servo_on_`/`ledState` 复位为 false。
- [ ] 正常 `DJ_ON_OK`/`DJ_OFF_OK` 每秒闪 1 次，`ERROR_COMMAND` 每秒闪 2 次。
- [ ] 心跳握手正常：STM32 每 100ms 发 `ACK\r\n`，ESP32 回 `@ACK_OK\r\n`；通信正常时 STM32 不会触发 500ms 超时急停。
