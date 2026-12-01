/**
 ****************************************************************************************************
 * @file        audio_voice_filter.h
 * @brief       语音频带滤波器的纯 C 接口。
 *
 * @details
 * 滤波器只处理交错的 16 位 PCM，不依赖 ES8388、I2S、DMA、按键或屏幕。
 ****************************************************************************************************
 */

#ifndef __AUDIO_VOICE_FILTER_H
#define __AUDIO_VOICE_FILTER_H

#include <stdint.h>

#define AUDIO_VOICE_FILTER_MAX_CHANNELS     2U
#define AUDIO_VOICE_FILTER_STAGE_COUNT      3U

/**
 * @brief  单个二阶 IIR 滤波器的系数与状态。
 */
typedef struct
{
    float b0;
    float b1;
    float b2;
    float a1;
    float a2;
    float z1;
    float z2;
} audio_voice_biquad_t;

/**
 * @brief  语音频带滤波器状态，每个声道包含高、陷、低三级滤波。
 */
typedef struct
{
    uint8_t channels;
    audio_voice_biquad_t sections[AUDIO_VOICE_FILTER_MAX_CHANNELS]
                                  [AUDIO_VOICE_FILTER_STAGE_COUNT];
} audio_voice_filter_t;

/**
 * @brief  初始化常开语音频带滤波器。
 * @param  filter      : 滤波器状态。
 * @param  sample_rate : PCM 采样率，必须大于 0。
 * @param  channels    : 声道数，最大为 AUDIO_VOICE_FILTER_MAX_CHANNELS。
 */
void audio_voice_filter_init(audio_voice_filter_t *filter,
                             uint32_t sample_rate,
                             uint8_t channels);

/**
 * @brief  对一块交错 PCM 执行高通、50 Hz 陷波和低通处理。
 * @param  filter      : 已初始化的滤波器状态。
 * @param  input       : 输入 PCM。
 * @param  output      : 输出 PCM，可以与 input 相同。
 * @param  frame_count : 每个声道的采样点数。
 */
void audio_voice_filter_process(audio_voice_filter_t *filter,
                                const int16_t *input,
                                int16_t *output,
                                uint32_t frame_count);

#endif
