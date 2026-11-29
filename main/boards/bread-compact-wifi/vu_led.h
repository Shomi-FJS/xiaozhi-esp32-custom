#ifndef _VU_LED_H_
#define _VU_LED_H_

#include <cstdint>
#include <mutex>

// 麦克风电平驱动 WS2812B 光柱（拾音器效果）
class VuLed {
public:
    static VuLed& GetInstance();

    void Init();
    // 由音频读取路径调用：16bit 单声道 PCM
    void Feed(const int16_t* data, int samples);

private:
    VuLed() = default;
    void Render(float level);

    void* strip_ = nullptr;          // led_strip_handle_t
    float level_ = 0.0f;
    float peak_ = 0.0f;
    // 严格对齐 vu_meter.ino：门限校准后固定，不做自适应（自适应会导致越用越迟钝）
    float gate_db_ = -54.0f;
    bool calibrated_ = false;
    int64_t calib_start_us_ = 0;
    double calib_sum_ = 0.0;
    int calib_cnt_ = 0;
    int64_t last_peak_us_ = 0;
    int64_t last_render_us_ = 0;
    std::mutex mutex_;
};

// C 链接的弱符号钩子：no_audio_codec.cc 调用，本文件提供实现
extern "C" void VuLedFeedAudio(const int16_t* data, int samples);

#endif
