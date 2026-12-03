/**
 ****************************************************************************************************
 * @file        audio_voice_denoise.h
 * @brief       单麦克风自适应频谱降噪接口。
 *
 * @details
 * 输入必须是交错的 16 位 PCM，每次处理 AUDIO_DENOISE_HOP_SIZE 帧。
 * 降噪模块不依赖 I2S、ES8388、DMA、按键、屏幕或文件系统。
 ****************************************************************************************************
 */

#ifndef __AUDIO_VOICE_DENOISE_H
#define __AUDIO_VOICE_DENOISE_H

#include <stdint.h>

#include "arm_math.h"

/* FFT 点数、每次前进的帧数，以及实数 FFT 产生的频点数。 */
#define AUDIO_DENOISE_FFT_SIZE      512U
#define AUDIO_DENOISE_HOP_SIZE      256U
#define AUDIO_DENOISE_BIN_COUNT     (AUDIO_DENOISE_FFT_SIZE / 2U + 1U)
#define AUDIO_DENOISE_MAX_CHANNELS  2U

/**
 * @brief  自适应频谱降噪运行状态。
 */
typedef struct
{
    arm_rfft_fast_instance_f32 fft;  /* CMSIS-DSP 实数 FFT 实例。 */

    float32_t window[AUDIO_DENOISE_FFT_SIZE];  /* Hann 窗系数。 */
    float32_t fft_input[AUDIO_DENOISE_FFT_SIZE];  /* FFT 时域输入。 */
    float32_t fft_output[AUDIO_DENOISE_FFT_SIZE]; /* FFT 频域结果。 */

    float32_t previous_input[AUDIO_DENOISE_MAX_CHANNELS][AUDIO_DENOISE_HOP_SIZE];  /* 上一块输入。 */
    float32_t overlap_output[AUDIO_DENOISE_MAX_CHANNELS][AUDIO_DENOISE_HOP_SIZE]; /* 重叠相加尾部。 */

    float32_t noise_power[AUDIO_DENOISE_MAX_CHANNELS][AUDIO_DENOISE_BIN_COUNT]; /* 背景噪声估计。 */
    float32_t clean_power[AUDIO_DENOISE_MAX_CHANNELS][AUDIO_DENOISE_BIN_COUNT]; /* 估计后语音功率。 */
    float32_t gain_state[AUDIO_DENOISE_MAX_CHANNELS][AUDIO_DENOISE_BIN_COUNT];  /* 平滑后的频点增益。 */

    uint8_t channels;
    uint8_t noise_initialized[AUDIO_DENOISE_MAX_CHANNELS];
} audio_voice_denoise_t;

/**
 * @brief  初始化自适应频谱降噪。
 * @param  denoise  : 降噪状态。
 * @param  channels : 声道数，最大为 AUDIO_DENOISE_MAX_CHANNELS。
 */
void audio_voice_denoise_init(audio_voice_denoise_t *denoise,
                              uint8_t channels);

/**
 * @brief  处理一块 PCM，并自适应更新背景噪声频谱。
 * @param  denoise     : 已初始化的降噪状态。
 * @param  input       : 输入 PCM。
 * @param  output      : 输出 PCM，可以与 input 相同。
 * @param  frame_count : 每个声道的帧数，必须等于 AUDIO_DENOISE_HOP_SIZE。
 */
void audio_voice_denoise_process(audio_voice_denoise_t *denoise,
                                 const int16_t *input,
                                 int16_t *output,
                                 uint32_t frame_count);

#endif
