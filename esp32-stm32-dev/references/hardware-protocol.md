# 硬件引脚与通信协议

## 1. 开发板与引脚占用

模组：ESP32-S3-N16R8（16MB Flash + 8MB Octal PSRAM）；小智面包板 `bread-compact-wifi`。

| 功能 | GPIO | 说明 |
|---|---|---|
| 板载 CH340 串口 | TX 43 / RX 44（UART0） | 烧录口与 115200 控制台，COM3；上电 ROM 日志也在这一路 |
| 原生 USB | 19 / 20 | USB Serial/JTAG，接 USB 时不要占用 |
| 麦克风 INMP441 | WS 4 / SCK 5 / DIN 6 | 小智音频输入 |
| 功放 MAX98357A | DOUT 7 / BCLK 15 / LRCK 16 | 小智音频输出 |
| OLED SSD1306 | SDA 41 / SCL 42 | 128×32 或 128×64 |
| BOOT 键 | 0 | 小智启动阶段用于配网；正常运行时被改作急停/解除急停切换键 |
| 触摸键 / 音量键 | 47 / 40 / 39 | 小智原有按键 |
| 板载 LED | 48 | 小智原有状态灯 |
| **舵机 UART1** | **TX 17 / RX 18** | 17→STM32 PA10，18←STM32 PA9，9600 8N1，必须共地 |
| **状态指示灯** | **21** | 外接 LED，高电平点亮（推挽输出） |
| 禁止占用 | 26–37 | Flash/OPI PSRAM 内部占用；另外 0/3/45/46 是 strapping 脚，上电时不要被外设拉错电平 |

独立 Arduino 测试程序 `esp32_stm32_toggle` 的接线不同：它用 **UART0 的丝印 TX/RX（GPIO43/44）** 直连 STM32 PA10/PA9 和 CH340，所以烧录前要拔掉 STM32 TX→ESP RX 这根线，否则 CH340 与 STM32 抢 RX 导致 `no sync reply`；小智固件改用 UART1（17/18），不占 UART0。

## 2. UART 协议（小智 ↔ STM32）

ESP32 发出帧格式固定为 `@指令\r\n`；STM32 的 `Serial.c` 状态机只在收到 `@` 时开始收包，`\r\n` 结束。STM32 回传不带 `@`。

| ESP32 发送 | STM32 回传 | 含义 |
|---|---|---|
| `@DJ_ON\r\n` | `DJ_ON_OK\r\n` | 舵机转到 180° |
| `@DJ_OFF\r\n` | `DJ_OFF_OK\r\n` | 舵机回到 0° |
| `@EMERGENCY_STOP\r\n` | `EMERGENCY_STOP\r\n` | 急停：STM32 `servo_stop()` 并锁存 `EmergencyStop=1` |
| `@RELEASE_STOP\r\n` | `RELEASE_STOP_OK\r\n` | 解除急停锁存并自动 `servo_setangle(0)` 回 0° 安全位；ESP32 收到后熄灭常亮灯并置 `servo_on_=false`/`ledState=false` |
| 未知指令 / 急停期间收到 `DJ_ON`/`DJ_OFF` | `ERROR_COMMAND\r\n` | 错误提示，ESP32 每秒闪 2 次（急停锁定时不覆盖常亮） |

- 所有指令超时 0.1s 重发，最多重试 5 次；急停期间 ESP32 拒绝 `rotate`/`@DJ_OFF` 等运动指令。
- 心跳：STM32 每 100ms 发 `ACK\r\n`，ESP32 收到后立即回 `@ACK_OK\r\n`（必须带 `@`）；STM32 超过 500ms 没收到任何帧会自己 `servo_stop()`、锁存急停并发 `EMERGENCY_STOP\r\n`（上电 2s 宽限期）。STM32 计时用 TIM3 1ms 中断，不能动 TIM2（已被舵机 PWM 占用）。
- 急停同步：急停锁存期间 STM32 每 300ms 重发一次 `EMERGENCY_STOP\r\n`（恢复瞬间那唯一一帧丢失时，ESP32 会与 STM32 状态失步、长按 GPIO0 发成 `@EMERGENCY_STOP` 而无法解除）；ESP32 侧只在状态真正翻转时记日志/入应答队列，重复帧直接忽略。重新插线不会自动解除急停，仍需长按 GPIO0 1s 或语音“解除急停”。
- STM32 端 `servo_stop()` 用 `pwm_setcompare2(0)` 停止输出 50Hz 脉冲（舵机失电/无保持力矩，不是机械刹车）；必须配合 `EmergencyStop` 标志锁存，否则后续 `DJ_ON` 会把舵机重新转动。
- STM32 OLED 每行最多 16 个字符：`EMERGENCY_STOP` 14 字符、`RELEASE_STOP_OK` 15 字符可显示；`EMERGENCY_STOP_OK` 17 字符会溢出。

## 3. GPIO21 状态灯

- 收到 `DJ_ON_OK` 或 `DJ_OFF_OK`：每秒闪 1 次（亮 150ms，灭 850ms）
- 收到 `ERROR_COMMAND`：每秒闪 2 次（亮 150ms、灭 150ms、亮 150ms、灭 550ms）
- 收到 `EMERGENCY_STOP`：常亮并锁定；普通 OK/ERROR 灯光不覆盖
- 只在收到 `RELEASE_STOP_OK` 后解除常亮（回到熄灭）
- 接收逻辑在独立 FreeRTOS 任务里持续读 UART1；不要在 MCP/按键回调里同步轮询串口，否则 STM32 主动发来的急停会漏掉。

## 4. GPIO0 按键（小智固件与独立测试固件行为一致）

- 小智 `compact_wifi_board.cc` 中 GPIO0 已经由 `boot_button_` 注册为按键，**不要再用 `gpio_config` 重复初始化 GPIO0**；构造时 `Button(BOOT_BUTTON_GPIO, false, 1000)` 把长按阈值设为 1s（默认 1.5s）。
- 短按：`boot_button_.OnClick` → `servo_controller_->ToggleServo()` → 发 `@DJ_ON\r\n` / `@DJ_OFF\r\n` 翻转；急停期间拒绝发送。
- 长按 1s：`boot_button_.OnLongPress` → `servo_controller_->ToggleEmergencyStop()` → 急停 / 解除急停切换。
- `kDeviceStateStarting` 阶段单击仍保留原来的配网入口（`EnterWifiConfigMode`），长按不触发急停；语音唤醒和触摸键不受影响。
- 按键触发的串口收发放到独立 `servo_button` 任务（通过队列 `button_queue_` 区分 action），不在按键回调里阻塞等待 0.1s×5 应答。
- 状态来源：`emergency_stop_` 为 true → 当前是急停，长按发 `@RELEASE_STOP\r\n`；否则长按发 `@EMERGENCY_STOP\r\n`。第一次按下的确认由 STM32 回传的 `EMERGENCY_STOP\r\n` 置位。
- 独立 Arduino 测试固件 `esp32_stm32_toggle` 同样短按翻转 `DJ_ON`/`DJ_OFF`、长按 1s 切换急停/解除急停，急停期间短按被拒绝；灯效、0.1s×5 重发与第 2、3 节一致。

## 5. MCP 工具（小智语音）

`servo_controller.h` 注册：

- `self.servo.rotate`：说“舵机旋转/打开舵机” → `@DJ_ON\r\n`
- `self.servo.reset`：说“舵机复位/舵机回复/关闭舵机” → `@DJ_OFF\r\n`；若正在急停，则改走解除急停流程
- `self.servo.emergency_stop`：说“急停/紧急停止” → `@EMERGENCY_STOP\r\n`
- `self.servo.release_stop`：说“解除急停/急停复位/恢复运行” → `@RELEASE_STOP\r\n`
