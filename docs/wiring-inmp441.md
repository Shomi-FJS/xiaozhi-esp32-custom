# 硬件接线说明（INMP441 + MAX98357A + WS2812B）

本文档描述本固件在 **bread-compact-wifi** 板型上的实际接线。
适用于将板载 PDM 模拟麦克风替换为 **INMP441 数字 I2S 麦克风**、外接 I2S 功放与 30 颗 WS2812B 灯带的场景。

---

## 1. 硬件清单

| 模块 | 型号 | 数量 | 说明 |
|---|---|---|---|
| 主控 | ESP32-S3（N16R8，16MB Flash / 8MB PSRAM）| 1 | bread-compact-wifi 板型 |
| 数字麦克风 | INMP441 | 1 | I2S 输出，24bit |
| 音频功放 | MAX98357A | 1 | I2S DAC + Class-D 功放 |
| 灯带 | WS2812B | 30 颗 | 单线控制，5V 供电 |
| 扬声器 | 4Ω 3W | 1 | 接 MAX98357A 输出 |

---

## 2. 接线总表

### 2.1 INMP441 数字麦克风

| INMP441 引脚 | 接到 | 说明 |
|---|---|---|
| `VDD` | **3.3V** | ⚠️ **严禁接 5V**，会烧毁器件 |
| `GND` | GND | 必须与主控共地 |
| `L/R` | GND | 接地 = 左声道输出（本固件按单声道处理）|
| `SCK` | **GPIO5** | I2S 位时钟 |
| `WS` | **GPIO4** | I2S 帧同步（左右声道选择）|
| `SD` | **GPIO6** | I2S 数据输出 |

### 2.2 MAX98357A 功放

| MAX98357A 引脚 | 接到 | 说明 |
|---|---|---|
| `VIN` | **5V** | 供电电压越高输出功率越大 |
| `GND` | GND | 共地 |
| `LRC` | **GPIO16** | 左右声道时钟 |
| `BCLK` | **GPIO15** | 位时钟 |
| `DIN` | **GPIO7** | 数据输入 |
| `GAIN` | 悬空 | 默认 9dB 增益 |
| `SD` | 悬空 | 悬空即使能（拉低则静音）|

扬声器接 `+` / `-` 两个输出端。

### 2.3 WS2812B 灯带

| 灯带引脚 | 接到 | 说明 |
|---|---|---|
| `5V` | **5V** | ⚠️ 30 颗满亮约 600mA，建议独立供电 |
| `GND` | GND | 必须与主控共地 |
| `DIN` | **GPIO18** | 数据输入（首颗灯的 DIN）|

---

## 3. 接线示意

```
                    ┌─────────────────────┐
                    │     ESP32-S3        │
                    │   (bread-compact)   │
                    │                     │
   INMP441          │                     │          MAX98357A
  ┌────────┐        │                     │         ┌────────┐
  │ VDD ───┼────────┤ 3V3                 │         │ VIN ───┼──── 5V
  │ GND ───┼────────┤ GND                 │         │ GND ───┼──── GND
  │ L/R ───┼────────┤ GND                 │         │ LRC ───┼──── GPIO16
  │ SCK ───┼────────┤ GPIO5               │         │ BCLK ──┼──── GPIO15
  │ WS  ───┼────────┤ GPIO4               │         │ DIN ───┼──── GPIO7
  │ SD  ───┼────────┤ GPIO6               │         │ GAIN ──┼──── (悬空)
  └────────┘        │                     │         │ SD ────┼──── (悬空)
                    │                     │         └───┬────┘
                    │                     │             │
                    │                GPIO18├─────────┐   ├── 扬声器 4Ω/3W
                    │                     │         │
                    └─────────────────────┘         │
                                                    │
                                          WS2812B 灯带（30 颗）
                                          ┌──────────────────┐
                                          │ DIN ← GPIO18     │
                                          │ 5V  ← 5V（独立） │
                                          │ GND ← GND（共地）│
                                          └──────────────────┘
```

---

## 4. 关键注意事项

### 4.1 供电（最常见故障源）

30 颗 WS2812B 满亮 + 功放峰值 + ESP32-S3 WiFi 峰值合计可达 **1.4A**，
普通 USB 2.0 端口（500mA）无法承载，会触发 **Brownout 欠压复位**。

典型症状：
```
E BOD: Brownout detector was triggered
rst:0x3 (RTC_SW_SYS_RST)
```

**建议**：
- 使用 **5V/2A 以上**独立电源适配器
- 灯带 5V 单独供电，与主控共地即可
- 若只能单电源，可将 `VU_MAX_BRIGHT` 降至 45（当前默认 80）

### 4.2 引脚冲突

INMP441 占用的 **GPIO5 / GPIO6** 与板载 **PDM 麦克风**完全相同。
使用 INMP441 时**必须断开板载 PDM 麦克风的信号线**，否则两路信号会互相干扰。

固件侧对应配置（`main/boards/bread-compact-wifi/config.h`）：

```c
#define AUDIO_I2S_METHOD_SIMPLEX      // 使用 Simplex（收发独立 I2S）
// #define AUDIO_I2S_MIC_USE_PDM      // 已注释：改用外接 I2S 麦克风
```

### 4.3 线材与走线

- I2S 信号线建议**短于 15cm**，过长会导致时钟抖动、录音出现周期性噪声
- SCK / WS / SD 三根线尽量**远离**灯带数据线与功放输出线
- 所有模块必须**共地**，否则会出现严重底噪

### 4.4 电平匹配

INMP441 与 MAX98357A 均为 3.3V 逻辑，可直接连接 ESP32-S3，无需电平转换。
WS2812B 数据线理论需要 5V 电平，实测 3.3V 在短线下可正常工作；
若出现闪烁或颜色异常，可在 DIN 前加一级电平转换（如 74HCT245）。

---

## 5. 验证接线是否正确

### 5.1 麦克风

烧录后唤醒设备，观察串口日志应有：

```
I (13562) AudioCodec: Set input enable to true
I (xxxxx) Application: Wake word detected: 你好小智
```

若长时间无法唤醒，检查 `VDD` 是否为 3.3V、`L/R` 是否接地。

### 5.2 灯带

开机会有 2 秒底噪校准期（灯带全灭），随后应随环境音量显示光柱。
若无任何反应，确认 `DIN` 接在 GPIO18、灯带 5V 与 GND 已接通。

### 5.3 功放

触发一次对话，应能听到提示音与语音回复。
若完全无声，检查 `SD` 引脚是否被拉低（拉低即静音）、`VIN` 是否有 5V。

---

## 6. 编译与烧录

```bash
# 编译
idf.py build

# 烧录（COM 口按实际修改）
idf.py -p COM3 flash monitor
```

本项目另提供 Windows 下的增量编译与烧录脚本：

```powershell
.\fast_build.ps1      # 增量编译（-j2 规避 cc1plus 内存溢出）
.\flash_pdm.ps1       # 烧录
```

---

## 7. 相关源码位置

| 功能 | 文件 |
|---|---|
| 引脚定义 | `main/boards/bread-compact-wifi/config.h` |
| 板级初始化 | `main/boards/bread-compact-wifi/compact_wifi_board.cc` |
| VU 灯带驱动 | `main/boards/bread-compact-wifi/vu_led.cc` |
| 音频增益 | `main/audio/codecs/no_audio_codec.cc` |

---

*本文档对应固件版本 v2.6.1-custom。*
