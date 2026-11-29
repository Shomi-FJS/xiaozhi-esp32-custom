# 开发记录与问题排查笔记

本文档记录本固件定制过程中遇到的关键问题、根因分析与解决方案，供后续维护参考。

**环境**：ESP32-S3（N16R8）/ ESP-IDF v6.1.1 / bread-compact-wifi 板型
**服务端**：xiaozhi-esp32-server（Docker 部署于阿里云）/ DeepSeek LLM

---

## 一、硬件变更

### 1.1 麦克风：板载 PDM → INMP441（I2S）

**背景**：板载 PDM 模拟麦克风灵敏度不足，远场唤醒率低。

**变更**：
```c
// main/boards/bread-compact-wifi/config.h
#define AUDIO_I2S_METHOD_SIMPLEX      // 收发独立 I2S
// #define AUDIO_I2S_MIC_USE_PDM      // 已注释

#define AUDIO_I2S_MIC_GPIO_WS   GPIO_NUM_4
#define AUDIO_I2S_MIC_GPIO_SCK  GPIO_NUM_5
#define AUDIO_I2S_MIC_GPIO_DIN  GPIO_NUM_6
```

**关键约束**：INMP441 与板载 PDM 麦**共用 GPIO5/6**。切换时必须断开 PDM 信号线，否则两路信号互相干扰导致录音异常。

**踩坑**：曾因 PDM 方式下的底噪未做基线校准，导致 VU 灯带常亮。

### 1.2 VU 灯带（WS2812B）

| 参数 | 值 |
|---|---|
| 数据引脚 | GPIO18 |
| 灯珠数量 | 30 |
| 亮度上限 | 80 / 255 |
| 算法 | 开机 2s 底噪校准 + 门限固定 |

**校准逻辑**（`vu_led.cc`）：启动后采集 2 秒环境底噪，取均值作为基线，门限 = 基线 + 固定偏移。避免"安静环境下灯带常亮"与"嘈杂环境下完全不亮"两个极端。

### 1.3 供电不足导致的 Brownout

**现象**：
```
E BOD: Brownout detector was triggered
rst:0x3 (RTC_SW_SYS_RST)
```
每次启动必现，发生在 `Set input enable to true` 之后约 10ms。

**功耗实测估算**：

| 部件 | 峰值电流 |
|---|---|
| 30×WS2812B @亮度80 | ~600 mA |
| MAX98357A 功放 | ~500 mA |
| ESP32-S3 + WiFi | ~350 mA |
| **合计** | **≈1.45 A** |

**排查结论**：把灯带亮度从 80 逐步降至 45、20，**故障点纹丝不动**——与灯带无关，是功放与麦克风同时启用瞬间的电流冲击超过电源能力。

**建议**：使用 5V/2A 以上独立电源；灯带 5V 单独供电并与主控共地。普通 USB 2.0 端口（500mA）无法承载。

---

## 二、固件改进

### 2.1 音频增益：I2S 路径此前完全无效

**问题**：切换 INMP441 后，`SetInputGain(3.0f)` 调了没有任何效果。

**根因**（`main/audio/codecs/no_audio_codec.cc`）：

```cpp
// I2S 路径的 Read()：只做位转换，完全没有 input_gain_ 处理
for (int i = 0; i < samples; i++) {
    int32_t value = bit32_buffer[i] >> 12;
    dest[i] = (int16_t)value;
}
// ← 增益代码缺失

// PDM 路径：有增益，但强制取整
int gain_factor = (int)input_gain_;   // 3.0 以下的小数倍全部丢失
```

**修复**：两条路径统一改为 **Q8 定点运算**（精度 1/256）：

```cpp
const int32_t gain_q8 = (int32_t)(input_gain_ * 256.0f + 0.5f);
int32_t amplified = (dest[i] * gain_q8) >> 8;
```

**效果**：`SetInputGain(1.12f)` 这类小数倍增益可精确生效。

### 2.2 思考提示音（多轮迭代）

**目标**：大模型推理空窗期给出听觉反馈，类似 ChatGPT 的搜索音。

**迭代过程**：

| 版本 | 方案 | 问题 |
|---|---|---|
| v1 | 在 `SendStopListening()` 后触发 | **AutoStop 模式下设备从不发 `listen stop`**，状态机全程 `listening ↔ speaking`，永不触发 |
| v2 | 改为 `stt` 消息触发 | `stt` 与 `tts start` **同毫秒到达**，谁先被处理决定成败 → 时有时无 |
| v3 | `tts_received_` 同步标志 | ✅ 消息到达即置位，彻底消除竞态 |
| v4 | 服务器 `thinking` 消息 | ✅ 联网搜索场景精准触发 |

**状态判断的演进**（同样踩过坑）：

```cpp
// 白名单（错误）：只允许 idle/listening
if (st != kDeviceStateIdle && st != kDeviceStateListening) return;
// → AutoStop 模式永远处于 listening/speaking，被全部拦截

// 黑名单（正确）：只在异常状态静音
bool blocked = (st == kDeviceStateConnecting || st == kDeviceStateNotifying ||
                st == kDeviceStateAudioTesting || st == kDeviceStateWifiConfiguring ||
                st == kDeviceStateStarting || st == kDeviceStateUnknown);
```

**竞态修复**（关键）：

```cpp
// tts start 消息解析处——同步置位，不等 Schedule 任务执行
tts_received_ = true;

// stt 处理处
bool is_tool_echo = !message.empty() && message[0] == '%';  // 排除 "% web_search" 回显
if (!is_tool_echo && !tts_received_) {
    StartThinkingSound(true, false);
}
```

**另一个坑**：`PlaySound()` 内含 Ogg 解包与解码队列操作，**不能在 esp_timer 回调上下文中执行**，必须 `Schedule()` 回主任务。

**音效参数**：

| 版本 | 时长 | 循环间隔 | 来源 |
|---|---|---|---|
| 初版 | 1.0s | 950ms | Python 合成（180+186Hz 拍频）|
| 现版 | 1.5465s | 1620ms | `magic-scifi-heal-01.mp3` 裁剪 |

### 2.3 聆听提示音

进入聆听状态时播放 `popup.ogg`（水滴音），无条件播放，明确告知用户"已开始收音"。

---

## 三、服务端改进

### 3.1 ASR 修复

**问题**：语音识别完全无响应。

**根因**：本地 ASR 服务地址配置为空，请求发往了不存在的端点。

**修复**：配置指向本地 XiaomiMiMo ASR 服务地址。

### 3.2 天气插件（和风 → 免费源）

**根因**：和风天气的 API Key 与 host 不匹配（付费版 key 请求了免费版域名）。

**方案**：改用免费数据源（无需 key），避免额度与域名绑定问题。

### 3.3 联网搜索主动触发

**问题**：模型不会主动调用 `web_search`。

**根因**：工具描述写的是"当用户**明确需要**联网搜索问题时使用"——措辞保守，模型倾向不用。

**修复**：改为强制性描述，列举必须搜索的场景（新闻、价格、人物近况、政策、赛事、2025 年后事件），并注明"宁可多搜一次，也不要用可能过时的记忆回答"。

### 3.4 退出意图识别

**问题**：说"退下吧"，设备继续聆听。

**根因**：`handle_exit_intent` 描述仅"当用户想结束对话或需要退出系统时调用"，模型识别不出口语表达。

**修复**：描述中列举常见说法——退下吧 / 退下 / 没事了 / 你可以走了 / 不用了 / 先这样 / 休息吧 / 睡吧 / 拜拜 / 再见 / 结束 / 不聊了 / 闭嘴。

### 3.5 音乐播放"张冠李戴"

**问题**：点 A 歌，播放了 D 歌。

**双重根因**（`play_music.py`）：

```python
# 坑一：相似度阈值只有 0.4，稍像就匹配
if ratio > highest_ratio and ratio > 0.4:

# 坑二：匹配失败后静默随机播放
if best_match:
    await play_local_music(conn, specific_file=best_match)
    return True
await play_local_music(conn)   # ← 没匹配到就随机播一首
```

**修复**：
1. 算法改为「包含关系优先（0.9+）+ 相似度阈值 0.68」，无匹配返回 `None`
2. `play_music()` 入口增加歌名预检，曲库无此歌时明确回复"没找到"，不再随机顶替

**验证**：
```
[光年之外] -> 邓紫棋 - 光年之外.mp3 (0.94)
[十年]     -> 陈奕迅 - 十年.mp3 (0.93)
[完全不存在的歌曲] -> None   ← 正确拒绝
```

**附带修复**：该文件只有 `TAG` 没有 `logger`，添加日志时触发 `NameError`，已补 `setup_logging()`。

---

## 四、OTA 空中升级

设备 USB 掉线时，通过 OTA 完成固件更新。

### 4.1 核心障碍与解法

| 障碍 | 解法 |
|---|---|
| OTA 返回 `http://xiaozhi.server.com:8002`（内网占位域名）| nginx 层 `sub_filter` 改写为公网域名 |
| `ai_ota.firmware_path` 用相对路径一直 404 | 改为**绝对路径** `/uploadfile/xiaozhi_2.6.1.bin` |
| 设备只认更高版本 | `PROJECT_VER` 2.6.0 → 2.6.1 |
| 推送 CI 配置被拒 | `gh auth refresh -s workflow` |

### 4.2 nginx 改写配置

```nginx
location /xiaozhi/ {
    proxy_pass http://127.0.0.1:8003;
    sub_filter 'http://xiaozhi.server.com:8002' 'https://xz.example.com';
    sub_filter_once off;
    sub_filter_types application/json text/html;
}
```

**踩坑**：`sed -i` 处理含 `/` 的替换串会报 `unsupported command /`，必须用 Python 做字符串替换。

### 4.3 令牌机制

OTA 请求返回的 URL 是 UUID，映射存于 Redis：

- `ota:id:{uuid}` → `ai_ota.id`
- `ota:download:count:{uuid}` → 剩余下载次数
- TTL 约 24 小时，每次请求生成新 UUID

### 4.4 升级触发条件

`CheckVersion()` 仅在设备**启动时**执行一次（`application.cc:546`）。因此：

- 语音说"重启设备"**无效**——`self.reboot` 工具被标记为 user-only，模型无权限调用
- 必须**物理断电重上**

---

## 五、关键踩坑汇总

| 问题 | 根因 | 解法 |
|---|---|---|
| 串口工具连上就复位设备 | DTR/RTS 引脚控制 | 使用 no-reset 模式的监听脚本 |
| 编译报 `cc1plus: out of memory` | 并行编译大文件内存不足 | `ninja -j 2` |
| `git config` 写入失败 | `.gitconfig.lock` chmod 权限拒绝 | 直接用编辑器改 `~/.gitconfig` |
| 浅克隆推送失败 | `depth=1` 缺父对象 | `git fetch --unshallow` |
| `gh release create` 返回 404 | 默认取 `origin`（指向上游）| 加 `-R <owner/repo>` 指定目标 |
| `gen_lang.py` 生成的常量丢失 | 手动改生成产物 | 确认脚本自动扫描 `assets/common/*.ogg`，无需改脚本 |

---

## 六、环境与工具

### 6.1 编译

```powershell
.\fast_build.ps1      # 增量编译，-j2 规避内存溢出
.\flash_pdm.ps1       # 烧录
```

**关键点**：直接调 `ninja -C build -j 2` 跳过 CMake 重新配置，将全量编译从 2 分钟压缩到 40 秒左右。

**注意**：`main/CMakeLists.txt` 用 `file(GLOB COMMON_SOUNDS ...)` 收集音效，**新增 ogg 后必须 `touch main/CMakeLists.txt`** 触发重新扫描。

### 6.2 串口监听

Windows 下用 `idf.py monitor` 或 esptool 打开串口会触发 DTR/RTS 复位设备，导致启动日志被截断。
需使用仅读取、不操作控制线的脚本（`monitor_noreset.py`）。

### 6.3 音频转码

服务器容器内有 ffmpeg，可用于音效格式转换：

```bash
ffmpeg -y -i input.mp3 -c:a libopus -b:a 40k -ar 16000 -ac 1 output.ogg
```

---

## 七、已知限制

1. **供电敏感**：灯带亮度 80 时对电源要求较高，供电不足会触发 Brownout，建议 5V/2A
2. **引脚冲突**：INMP441 与板载 PDM 麦共用 GPIO5/6，不可同时接入
3. **OTA 配置非持久**：nginx 配置与 `/uploadfile` 固件在容器内，`docker restart` 保留，但镜像更新或容器重建会丢失
4. **思考音前置延迟**：`stt` 到达后立即播放，若模型响应极快（<300ms），提示音只响极短一瞬

---

## 八、版本信息

| 项目 | 版本 |
|---|---|
| 固件 | v2.6.1-custom |
| 上游基线 | xiaozhi-esp32 v2.6.0 |
| ESP-IDF | v6.1.1 |
| 许可证 | MIT License |

---

*本文档由开发过程中的排查记录整理而成，对应固件版本 v2.6.1-custom。*
