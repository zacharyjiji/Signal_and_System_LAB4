/**
 ****************************************************************************************************
 * @file        audio_voice_minion.h
 * @brief       双读头变调与三级滤波实现的小黄人变声效果。
 *
 * @details
 * 本模块只处理交错的 16 位 PCM，不依赖 ES8388、I2S、DMA、文件系统或按键。
 ****************************************************************************************************
 */

#ifndef __AUDIO_VOICE_MINION_H
#define __AUDIO_VOICE_MINION_H

#include <stdint.h>

#define AUDIO_VOICE_MINION_MAX_CHANNELS       2U
#define AUDIO_VOICE_MINION_FILTER_STAGE_COUNT 3U

/**
 * @brief  小黄人变声效果运行状态。
 */
typedef struct
{
    float b0;  /* 二阶滤波器前馈系数。 */
    float b1;
    float b2;
    float a1;  /* 二阶滤波器反馈系数。 */
    float a2;
    float z1;  /* 历史状态 1。 */
    float z2;  /* 历史状态 2。 */
} audio_voice_minion_biquad_t;

/**
 * @brief  双读头变调器及三级滤波器的固定内存状态。
 */
typedef struct
{
    int16_t ring[AUDIO_VOICE_MINION_MAX_CHANNELS][2048]; /* 每声道历史 PCM。 */
    int16_t envelope[768];                               /* Hann 交叉淡化窗。 */
    uint32_t write_index;                                /* 环形缓冲写入位置。 */
    uint32_t read_a_q16;                                 /* 读取头 A 的 Q16 位置。 */
    uint32_t read_b_q16;                                 /* 读取头 B 的 Q16 位置。 */
    uint32_t grain_phase;                                /* 当前颗粒相位。 */
    uint32_t pitch_step_q16;                             /* 每输出采样的读取步长。 */
    uint8_t channels;                                    /* 实际声道数。 */
    audio_voice_minion_biquad_t
        filters[AUDIO_VOICE_MINION_MAX_CHANNELS]
               [AUDIO_VOICE_MINION_FILTER_STAGE_COUNT]; /* 每声道三级滤波器。 */
} audio_voice_minion_t;

/**
 * @brief  初始化小黄人变声效果。
 * @param  effect      : 效果状态指针。
 * @param  sample_rate : 输入 PCM 的采样率，必须大于 0。
 * @param  channels    : 声道数，取值范围为 1 到 AUDIO_VOICE_MINION_MAX_CHANNELS。
 */
void audio_voice_minion_init(audio_voice_minion_t *effect,
                             uint32_t sample_rate,
                             uint8_t channels);

/**
 * @brief  清空变调缓冲和滤波器状态，下一次处理时从干净状态开始。
 */
void audio_voice_minion_reset(audio_voice_minion_t *effect);

/**
 * @brief  对一块交错 PCM 执行双读头变调和三级滤波。
 * @param  effect      : 已初始化的效果状态。
 * @param  input       : 输入 PCM，每个采样为 int16_t。
 * @param  output      : 输出 PCM，可以与 input 相同。
 * @param  frame_count : 每个声道的采样点数。
 * @param  channels    : 声道数，必须与初始化值一致。
 */
void audio_voice_minion_process(audio_voice_minion_t *effect,
                                const int16_t *input,
                                int16_t *output,
                                uint32_t frame_count,
                                uint8_t channels);

#endif
