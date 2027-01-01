// ============================================================
// ESP32-S3 -> STM32 (USART1, 9600 8N1)
// 接线: ESP32 板子丝印 TX (GPIO43) -> STM32 PA10 (USART1_RX)
//       ESP32 板子丝印 RX (GPIO44) <- STM32 PA9  (USART1_TX)
//       GND 共地
//       GPIO21 -> 外接 LED（高电平点亮，串限流电阻到 GND）
// 说明: 板子丝印 TX/RX 就是 UART0（GPIO43=TX, GPIO44=RX），
//       也就是烧录用的 CH340 所在的那路串口，这里直接用 Serial 收发。
// 协议: 发给 STM32 的帧必须带 '@' 包头、"\r\n" 结尾：
//       "@DJ_ON\r\n"          -> STM32 回 "DJ_ON_OK\r\n"       (舵机 180°)
//       "@DJ_OFF\r\n"         -> STM32 回 "DJ_OFF_OK\r\n"      (舵机 0°)
//       "@EMERGENCY_STOP\r\n" -> STM32 回 "EMERGENCY_STOP\r\n" (急停并锁存)
//       "@RELEASE_STOP\r\n"   -> STM32 回 "RELEASE_STOP_OK\r\n"(解除急停并回 0° 安全位)
//       急停期间发 DJ_ON/DJ_OFF 或未知指令 -> STM32 回 "ERROR_COMMAND\r\n"
//       心跳: STM32 每 100ms 发 "ACK\r\n"，ESP32 必须回 "@ACK_OK\r\n" 握手；
//             500ms 没握手 STM32 会自己触发急停并发 "EMERGENCY_STOP\r\n"
// 功能: 1. GPIO0 短按：DJ_ON / DJ_OFF 翻转（急停期间拒绝运动指令）；
//       2. GPIO0 长按 1s：急停 / 解除急停 切换；
//       3. 每条指令发完等对应回传，0.1s 没收到就重发，最多重发 5 次；
//       4. GPIO21 状态灯：DJ_ON_OK / DJ_OFF_OK 每秒闪 1 次；
//          ERROR_COMMAND 每秒闪 2 次；EMERGENCY_STOP 常亮，
//          只有收到 RELEASE_STOP_OK 才熄灭。
// ============================================================
#include <Arduino.h>
#include <string.h>

#define BTN_PIN          0      // 按键（BOOT），按下为低电平
#define ACK_PIN          21     // 状态灯，高电平点亮
#define ACK_TIMEOUT_MS   100    // 等回传超时 0.1s，超时重发
#define MAX_RETRIES      5      // 最多重发 5 次（含首次共 6 次，约 0.6s）
#define DEBOUNCE_MS      50     // 按键消抖
#define LONG_PRESS_MS    1000   // 按住 1s 判为长按

// GPIO21 状态灯节奏（1 秒周期）
#define LED_PERIOD_MS    1000
#define LED_PULSE_MS     150    // 每次点亮的时长
#define LED_ERR_GAP_MS   150    // 每秒 2 闪时两闪之间的熄灭时间

enum LedMode { MODE_OFF, MODE_OK, MODE_ERROR };

bool ledState = false;          // false=DJ_OFF, true=DJ_ON

// ---- 按键状态 ----
bool btnRaw = HIGH;             // 最近一次采样
bool btnStable = HIGH;          // 消抖后的稳定电平
unsigned long btnChangeTime = 0;// 原始电平最近一次变化的时刻
unsigned long btnPressTime = 0; // 稳定按下的时刻
bool longPressFired = false;    // 本次按下是否已触发长按

// ---- 指令发送 / 等回传 ----
const char *pendingCmd = nullptr;   // 正在等回传的指令，nullptr=空闲
const char *pendingAck = nullptr;   // 该指令期望的回传
uint8_t txAttempts = 0;             // 当前指令已发送次数
unsigned long lastSendTime = 0;     // 上次发送时刻

// ---- 回传接收 ----
char rxBuf[32];
uint8_t rxLen = 0;

// ---- 急停与状态灯 ----
bool emergencyStop = false;     // 收到 EMERGENCY_STOP 置位，收到 RELEASE_STOP_OK 清除
LedMode ledMode = MODE_OFF;     // 非急停时的灯效
bool ledOn = false;             // 当前灯输出

void updateLed()
{
  bool on;
  if (emergencyStop) {
    on = true;                  // 急停常亮，普通 OK/ERROR 灯效不覆盖
  } else {
    uint32_t phase = millis() % LED_PERIOD_MS;
    if (ledMode == MODE_OK) {
      on = phase < LED_PULSE_MS;                    // 亮 150ms，灭 850ms
    } else if (ledMode == MODE_ERROR) {
      on = phase < LED_PULSE_MS ||                  // 亮150 灭150 亮150 灭550
           (phase >= LED_PULSE_MS + LED_ERR_GAP_MS &&
            phase < 2 * LED_PULSE_MS + LED_ERR_GAP_MS);
    } else {
      on = false;
    }
  }
  if (on != ledOn) {
    digitalWrite(ACK_PIN, on ? HIGH : LOW);
    ledOn = on;
  }
}

// 处理从 STM32 收到的一整行（不含 \r\n）
void handleLine(const char *line)
{
  if (strcmp(line, "EMERGENCY_STOP") == 0) {
    emergencyStop = true;               // 常亮锁定
  } else if (strcmp(line, "RELEASE_STOP_OK") == 0) {
    emergencyStop = false;              // 解除常亮
    ledState = false;                   // STM32 已自动回 0°，下次短按先发 DJ_ON
    ledMode = MODE_OFF;
  } else if (strcmp(line, "DJ_ON_OK") == 0 || strcmp(line, "DJ_OFF_OK") == 0) {
    if (!emergencyStop) ledMode = MODE_OK;
  } else if (strcmp(line, "ERROR_COMMAND") == 0) {
    if (!emergencyStop) ledMode = MODE_ERROR;
  } else if (strcmp(line, "ACK") == 0) {
    // STM32 100ms 心跳：回 ACK_OK 握手，必须带 '@' 包头（STM32 状态机只认 '@'）
    Serial.print("@ACK_OK\r\n");
  }

  if (pendingCmd != nullptr && strcmp(line, pendingAck) == 0) {
    pendingCmd = nullptr;               // 收到对应回传，停止重发
    pendingAck = nullptr;
  }
}

// 逐字节读取回传并拼成一行，遇到 \r 或 \n 就判断整行
void pollFeedback()
{
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n') {
      if (rxLen > 0) {
        rxBuf[rxLen] = '\0';
        handleLine(rxBuf);
        rxLen = 0;
      }
    } else if (rxLen < sizeof(rxBuf) - 1) {
      rxBuf[rxLen++] = c;
    } else {
      rxLen = 0;                      // 行太长，整行丢弃
    }
  }
}

void sendPending()
{
  Serial.print(pendingCmd);           // UART0 TX(43) 直接发给 STM32
  txAttempts++;
  lastSendTime = millis();
}

// 发送一条新指令并开始等回传（覆盖尚未完成的旧指令）
void startCommand(const char *cmd, const char *ack)
{
  pendingCmd = cmd;
  pendingAck = ack;
  txAttempts = 0;
  sendPending();
}

// 短按：DJ_ON / DJ_OFF 翻转；急停期间拒绝运动指令
void onShortPress()
{
  if (emergencyStop) return;
  ledState = !ledState;
  if (ledState) startCommand("@DJ_ON\r\n", "DJ_ON_OK");
  else          startCommand("@DJ_OFF\r\n", "DJ_OFF_OK");
}

// 长按：急停 / 解除急停 切换
void onLongPress()
{
  if (emergencyStop) {
    startCommand("@RELEASE_STOP\r\n", "RELEASE_STOP_OK");
  } else {
    startCommand("@EMERGENCY_STOP\r\n", "EMERGENCY_STOP");
  }
}

void handleButton()
{
  bool raw = digitalRead(BTN_PIN);
  if (raw != btnRaw) {
    btnRaw = raw;
    btnChangeTime = millis();
  }
  // 原始电平稳定 DEBOUNCE_MS 后才更新按键状态
  if (raw != btnStable && millis() - btnChangeTime >= DEBOUNCE_MS) {
    btnStable = raw;
    if (btnStable == LOW) {             // 按下
      btnPressTime = millis();
      longPressFired = false;
    } else if (!longPressFired) {       // 未到长按就松开 -> 短按
      onShortPress();
    }
  }
  // 按住满 LONG_PRESS_MS 只触发一次长按
  if (btnStable == LOW && !longPressFired && millis() - btnPressTime >= LONG_PRESS_MS) {
    longPressFired = true;
    onLongPress();
  }
}

void setup()
{
  pinMode(BTN_PIN, INPUT_PULLUP);       // GPIO0 接按键，按下=低
  pinMode(ACK_PIN, OUTPUT);             // GPIO21 推挽输出，初始低电平
  digitalWrite(ACK_PIN, LOW);

  Serial.begin(9600);                   // TX=GPIO43, RX=GPIO44，9600 8N1 接 STM32
  delay(500);                           // 等上电 ROM 日志发完
  startCommand("@DJ_OFF\r\n", "DJ_OFF_OK");   // 上电先同步初始状态 DJ_OFF
}

void loop()
{
  pollFeedback();                       // 先处理 STM32 回传
  updateLed();                          // 刷新 GPIO21 灯效
  handleButton();                       // 扫描按键（短按/长按）

  // 急停期间中止未完成的运动指令（解除急停指令除外）
  if (pendingCmd != nullptr && emergencyStop &&
      strcmp(pendingCmd, "@RELEASE_STOP\r\n") != 0) {
    pendingCmd = nullptr;
    pendingAck = nullptr;
  }

  // 0.1s 没等到回传就重发，重发 MAX_RETRIES 次仍未收到则放弃
  if (pendingCmd != nullptr && millis() - lastSendTime >= ACK_TIMEOUT_MS) {
    if (txAttempts <= MAX_RETRIES) {
      sendPending();
    } else {
      pendingCmd = nullptr;
      pendingAck = nullptr;
    }
  }
}
