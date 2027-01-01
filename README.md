# esp32_stm32_toggle

ESP32-S3（Arduino 框架）读取 GPIO0 按键，通过 UART0 向 STM32 发送 `@指令\r\n` 控制舵机，并按 STM32 回传刷新 GPIO21 状态灯。

## 仓库内容

- `esp32_stm32_toggle.ino`：ESP32-S3 独立测试固件（UART0 GPIO43/44，9600 8N1）。
- `测试报告.pdf` / `测试报告.md`：通信周期、超时急停、异常帧、解除急停安全位与 15min 连续运行测试报告，附逻辑分析仪波形解码截图（原图在 `report_assets/`）。
- `esp32-stm32-dev/`：本项目的 ESP32 开发/编译/烧录 Skill（含 `SKILL.md`、协议参考、排障手册和一键编译烧录 PowerShell 脚本）。
- 小智语音固件（`xiaozhi-esp32-servo`，板型 `bread-compact-wifi`）在另一仓库维护；其串口协议与本工程一致，小智版使用 UART1（GPIO17/18）而不占用 UART0 烧录口。

## 逻辑分析仪实测波形

单帧心跳 `ACK\r\n`（9600 8N1）解码为 `0x41 0x43 0x4B 0x0D 0x0A`：

![单帧心跳 ACK 波形](report_assets/heartbeat_ack_frame.png)

## 接线

| ESP32-S3（小智面包板） | 目标 |
|---|---|
| 板子丝印 TX（GPIO43） | STM32 PA10（USART1_RX） |
| 板子丝印 RX（GPIO44） | STM32 PA9（USART1_TX） |
| GND | STM32 GND（共地） |
| GPIO0 按键 | 板上 BOOT 键，按下为低电平 |
| GPIO21 | 外接 LED（高电平点亮，串限流电阻到 GND） |

## 按键操作

| 操作 | 行为 |
|---|---|
| 短按 GPIO0 | `DJ_ON` / `DJ_OFF` 翻转，发送 `@DJ_ON\r\n` 或 `@DJ_OFF\r\n` |
| 长按 GPIO0 ≥ 1s | 急停 / 解除急停 切换：发 `@EMERGENCY_STOP\r\n` 或 `@RELEASE_STOP\r\n` |
| 急停期间短按 | 拒绝发送运动指令，需先长按解除急停 |

## 通信协议（9600 8N1）

| ESP32 发送 | STM32 回传 | 含义 |
|---|---|---|
| `@DJ_ON\r\n` | `DJ_ON_OK\r\n` | 舵机转到 180° |
| `@DJ_OFF\r\n` | `DJ_OFF_OK\r\n` | 舵机回到 0° |
| `@EMERGENCY_STOP\r\n` | `EMERGENCY_STOP\r\n` | 急停，STM32 停止 PWM 并锁存 |
| `@RELEASE_STOP\r\n` | `RELEASE_STOP_OK\r\n` | 解除急停锁存，STM32 自动回 0° 安全位 |
| 急停期间发运动指令 / 未知指令 | `ERROR_COMMAND\r\n` | 错误提示 |

- 心跳：STM32 每 100ms 发 `ACK\r\n`，ESP32 收到后立即回 `@ACK_OK\r\n`（必须带 `@` 包头，STM32 状态机只认 `@`）；
- 超时急停：STM32 超过 500ms 没收到 ESP32 任何帧，自动 `servo_stop()`、锁存急停并回 `EMERGENCY_STOP\r\n`；上电后 2s 内不判超时（等 ESP32 启动完）。

## 程序逻辑

- `setup()`：`Serial.begin(9600)` 使用 UART0（TX=GPIO43，RX=GPIO44），等待 500ms 后先发送 `@DJ_OFF\r\n` 同步初始状态；
- `loop()` 每轮依次：收 STM32 回传并拼行 → 刷新 GPIO21 灯效 → 扫描按键 → 急停时中止未完成的运动指令 → 超时重发；
- 回传重发：每条指令发出后等对应回传，0.1s 没收到就重发，最多重发 5 次（含首次共 6 次），仍未收到则放弃；
- 急停状态：收到 `EMERGENCY_STOP` 置位（灯常亮），只有收到 `RELEASE_STOP_OK` 才清除；`RELEASE_STOP_OK` 同时把 `ledState` 复位为 `false`（STM32 已自动回到 0° 安全位，下次短按先发 `@DJ_ON\r\n`）；
- GPIO21 状态灯（高电平点亮，1 秒周期）：
  - `DJ_ON_OK` / `DJ_OFF_OK`：每秒闪 1 次（亮 150ms，灭 850ms）；
  - `ERROR_COMMAND`：每秒闪 2 次（亮 150ms、灭 150ms、亮 150ms、灭 550ms）；
  - `EMERGENCY_STOP`：常亮并锁定，普通 OK/ERROR 灯效不覆盖；收到 `RELEASE_STOP_OK` 后熄灭。

## 使用说明

- Arduino IDE 打开 `esp32_stm32_toggle.ino`，开发板选 **ESP32S3 Dev Module**（esp32 core 2.0.7 测试通过）；不要开 `CDCOnBoot=cdc`，否则 `Serial` 不再是 UART0，STM32 收不到；
- 命令行编译 / 烧录（脚本会自动找 CH340 的 COM 口）：
  - 只编译：`& '.\esp32-stm32-dev\scripts\build_flash_toggle.ps1'`
  - 编译并烧录：`& '.\esp32-stm32-dev\scripts\build_flash_toggle.ps1' -Upload`（可加 `-Port COM3`）
- 烧录前先把 ESP32 与 STM32 之间的连线拔掉，否则 STM32 的 PA9 推挽输出会与 CH340 抢 RX 线导致烧录报 `no sync reply`；烧完再接回。
