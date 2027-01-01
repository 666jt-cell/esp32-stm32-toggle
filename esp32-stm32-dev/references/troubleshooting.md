# 排障速查

| 现象 | 原因与处理 |
|---|---|
| 没有 COM 口 / `Get-CimInstance Win32_PnPEntity` 查不到 | ESP32 未插、线只充电、CH340 掉线；换线/重插，确认出现 `USB-SERIAL CH340 (COM3)` |
| esptool `Could not open COM3, the port is busy or doesn't exist` | 串口监视器/其他终端占用，或设备被拔掉；关闭占用程序，重新插拔后重试，不要连续盲刷 |
| Arduino 编译报 `exec: "cmd": executable file not found in %PATH%` | 当前 PowerShell PATH 缺系统目录；先把 `C:\Windows\System32;C:\Windows;` 前置（脚本已处理） |
| `arduino-cli` 编译通过但 STM32 收不到 | 检查 FQBN `CDCOnBoot` 是否误设 `cdc`（本测试 sketch 必须 `default`，`Serial`=UART0）；检查丝印 TX/RX 交叉和共地 |
| esptool `no sync reply` | 拔掉 STM32 TX→ESP RX 连线（UART0 与 CH340 抢线）；按住 BOOT(GPIO0) 再复位；降波特率 115200；换线/换原生 USB 口 |
| ESP-IDF 激活提示 `idf5.5_py3.13_env ... not found` | 用了 PATH 默认 python；改用 Python 3.11（默认安装在 `$env:LOCALAPPDATA\Programs\Python\Python311\python.exe`）执行 `activate.py --export` |
| `idf.py` 报 `No module named 'click'` | `idf.py` 被错误 Python 执行；显式用 `C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe` 调用 `tools\idf.py` |
| 链接报 `cannot find D:/code/嵌入式/... Invalid argument` | 中文路径导致工具链问题；在 `D:\xz` junction 下构建，且确认已有 `build/` 的 ldgen 补丁可用 |
| 烧录成功但启动日志没有新 MCP 工具 | 确认烧的是 `D:\xz\build\xiaozhi.bin` 到 `0x20000`（不是旧文件/其他 COM 口）；核对编译产物时间；重启抓完整日志 |
| 启动日志 `Failed to initialize display` | 没接 SSD1306/未初始化，小智回退 `NoDisplay`；不影响舵机、Wi-Fi、MCP；不用改代码 |
| GPIO0 按键无反应 | 确认没有额外 `gpio_config(GPIO0)` 覆盖 `Button`；确认 `servo_controller_` 在 `InitializeTools()` 设置后再按；看串口日志是否出现 `GPIO0 click:` |
| 按 GPIO0 发急停但 STM32 没停 | STM32 端需已烧录包含 `servo_stop()` + `EmergencyStop` 锁存的 `main.c`；检查 `Serial.c` 是否要求 `@` 帧头，ESP32 必须发 `@EMERGENCY_STOP\r\n` |
| 急停后发 `@RELEASE_STOP` 没反应 | 确认 ESP32 发的是 `@RELEASE_STOP\r\n`（带 `@`），STM32 回 `RELEASE_STOP_OK\r\n`；检查 STM32 分支是否清 `EmergencyStop=0`、调用 `servo_setangle(0)` 回安全位并回包 |
| 急停时灯常亮但解除不灭 | 只有收到 `RELEASE_STOP_OK` 才会清 `emergency_stop_`；检查 STM32 是否回 `RELEASE_STOP_OK\r\n`，以及 ESP32 RX 任务是否收到（日志 `RX: RELEASE_STOP_OK`） |
| 状态灯灯效不对 | 确认 GPIO21 高电平点亮、共地；`DJ_ON_OK`/`DJ_OFF_OK` 每秒 1 闪，`ERROR_COMMAND` 每秒 2 闪，急停常亮 |
| 语音说“急停”无效 | 确认 `MCP: Add tool: self.servo.emergency_stop` 在启动日志里；MCP 工具描述含触发词“急停/紧急停止”；STM32 返回 `EMERGENCY_STOP\r\n` |
| 小智 WiFi 配置丢失 | 之前执行了整片/多分区烧录；重新配网，或从备份恢复 `0x9000` NVS；以后日常只刷 `0x20000` app |
