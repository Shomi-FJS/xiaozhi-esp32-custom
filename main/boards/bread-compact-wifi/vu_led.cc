#include "vu_led.h"

#include "led_strip.h"
#include "esp_log.h"
#include "esp_timer.h"

#include <cmath>
#include <cstring>

#define VU_LED_PIN       18
#define VU_LED_COUNT     30
#define VU_MAX_BRIGHT    80        // 0-255，限制电流（对齐 vu_meter.ino 的 BRIGHTNESS=80）
#define VU_GATE_MARGIN   6.0f      // 门限高于校准底噪 dB（想让灯带更灵敏就调小）
#define VU_ABS_FLOOR_DB  -75.0f    // 绝对静音门限：仅作兜底
#define VU_RANGE_DB      28.0f     // 门限之上多少 dB 满格（对齐 vu_meter.ino）
#define VU_CALIBRATE_US  2000000LL // 开机校准时长 2 秒，期间不点亮
#define VU_RENDER_MS     33        // 约 30fps

static const char* TAG = "VuLed";

VuLed& VuLed::GetInstance() {
    static VuLed instance;
    return instance;
}

void VuLed::Init() {
    led_strip_config_t strip_config = {};
    strip_config.strip_gpio_num = VU_LED_PIN;
    strip_config.max_leds = VU_LED_COUNT;

    led_strip_rmt_config_t rmt_config = {};
    rmt_config.resolution_hz = 10 * 1000 * 1000;
    rmt_config.mem_block_symbols = 64;

    led_strip_handle_t handle = nullptr;
    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "led_strip init failed: %s", esp_err_to_name(err));
        return;
    }
    strip_ = handle;
    led_strip_clear(handle);
    ESP_LOGI(TAG, "VU meter ready: %d leds on GPIO%d", VU_LED_COUNT, VU_LED_PIN);
}

void VuLed::Feed(const int16_t* data, int samples) {
    if (strip_ == nullptr || data == nullptr || samples <= 0) {
        return;
    }

    // 去直流后算 RMS
    double mean = 0.0;
    for (int i = 0; i < samples; i++) {
        mean += data[i];
    }
    mean /= samples;

    double sum = 0.0;
    for (int i = 0; i < samples; i++) {
        double d = (data[i] - mean) / 32768.0;
        sum += d * d;
    }
    float rms = (float)std::sqrt(sum / samples);
    float db = 20.0f * std::log10(rms + 1e-9f);
    if (db < -80.0f) db = -80.0f;

    // 异常帧抑制：正常语音 RMS 极少超过 -6dB（约 0.5 满量程），
    // 超过说明是缓冲区错位/削波产生的假数据；样本太少时 RMS 也不可信
    if (db > -6.0f || samples < 32) {
        return;
    }

    // 开机自动校准：前 2 秒取平均底噪（移植自 vu_meter.ino 的 CALIBRATE_MS 方案）
    // 单次采样对齐容易被瞬态带偏，取一段时间平均值更稳
    int64_t now = esp_timer_get_time();
    if (!calibrated_) {
        if (calib_start_us_ == 0) {
            calib_start_us_ = now;
        }
        if (now - calib_start_us_ < VU_CALIBRATE_US) {
            calib_sum_ += db;
            calib_cnt_++;
            return;  // 校准期间保持全灭
        }
        float amb = calib_cnt_ > 0 ? (float)(calib_sum_ / calib_cnt_) : -60.0f;
        if (amb < -75.0f) amb = -75.0f;
        if (amb > -25.0f) amb = -25.0f;
        gate_db_ = amb + VU_GATE_MARGIN;
        calibrated_ = true;
        ESP_LOGI(TAG, "VU calibrated: ambient=%.1f dB, gate=%.1f dB, range=%.0f dB",
                 amb, gate_db_, VU_RANGE_DB);
    }

    // 严格对齐 vu_meter.ino：门限校准后固定，不做自适应漂移
    float target = (db < gate_db_) ? 0.0f : (db - gate_db_) / VU_RANGE_DB;
    if (target > 1.0f) target = 1.0f;

    // 快起慢落
    if (target > level_) {
        level_ = target;
    } else {
        level_ = level_ * 0.80f + target * 0.20f;
    }
    if (level_ < 0.02f) level_ = 0.0f;

    // 峰值保持
    if (level_ >= peak_) {
        peak_ = level_;
        last_peak_us_ = now;
    } else if (now - last_peak_us_ > 300000) {
        peak_ -= 0.008f;
        if (peak_ < level_) peak_ = level_;
        if (peak_ < 0.02f) peak_ = 0.0f;
    }

    // 限频刷新
    if (now - last_render_us_ < VU_RENDER_MS * 1000) {
        return;
    }
    last_render_us_ = now;
    Render(level_);
}

void VuLed::Render(float level) {
    auto strip = (led_strip_handle_t)strip_;
    int lit = (int)(level * VU_LED_COUNT + 0.5f);
    if (lit > VU_LED_COUNT) lit = VU_LED_COUNT;

    for (int i = 0; i < VU_LED_COUNT; i++) {
        if (i < lit) {
            // 色相：底部绿(21845) -> 顶部红(0)
            uint32_t hue = (uint32_t)(21845L * (VU_LED_COUNT - 1 - i) / (VU_LED_COUNT - 1));
            uint8_t r, g, b;
            // 简化的 HSV->RGB（S=1, V=1）
            uint8_t region = hue / 10923;
            uint8_t rem = (hue % 10923) * 255 / 10923;
            switch (region) {
                case 0: r = 255; g = rem; b = 0; break;
                case 1: r = 255 - rem; g = 255; b = 0; break;
                default: r = 0; g = 255; b = rem; break;
            }
            uint8_t scale = (uint8_t)((255 - (lit - 1 - i) * 60 / VU_LED_COUNT) * VU_MAX_BRIGHT / 255);
            led_strip_set_pixel(strip, i, r * scale / 255, g * scale / 255, b * scale / 255);
        } else {
            led_strip_set_pixel(strip, i, 0, 0, 0);
        }
    }

    int pk = (int)(peak_ * VU_LED_COUNT + 0.5f);
    if (pk > 0 && pk <= VU_LED_COUNT) {
        uint8_t w = VU_MAX_BRIGHT;
        led_strip_set_pixel(strip, pk - 1, w, w, w);
    }

    led_strip_refresh(strip);
}

extern "C" void VuLedFeedAudio(const int16_t* data, int samples) {
    VuLed::GetInstance().Feed(data, samples);
}
