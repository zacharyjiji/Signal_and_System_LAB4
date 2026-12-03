/**
 ****************************************************************************************************
 * @file        audio_voice_denoise_advanced.h
 * @brief       仅用于离线录音的两遍高级语音降噪接口。
 *
 * @details
 * 第一遍扫描整段录音，逐频点建立背景噪声模型；第二遍重新读取原始 PCM，
 * 使用语音存在概率和 Wiener 类增益抑制噪声。模块只处理 16 位 PCM，
 * 不访问 I2S、DMA、SD 卡、按键、指示灯或文件系统。
 ****************************************************************************************************
 */

#ifndef __AUDIO_VOICE_DENOISE_ADVANCED_H
#define __AUDIO_VOICE_DENOISE_ADVANCED_H

#include <stdint.h>

#include "arm_math.h"

/* 离线高级降噪使用固定 512 点实 FFT、256 帧跳步和 50% 重叠。 */
#define AUDIO_DENOISE_ADVANCED_FFT_SIZE      512U
#define AUDIO_DENOISE_ADVANCED_HOP_SIZE      256U
#define AUDIO_DENOISE_ADVANCED_BIN_COUNT     \
    (AUDIO_DENOISE_ADVANCED_FFT_SIZE / 2U + 1U)
#define AUDIO_DENOISE_ADVANCED_MAX_CHANNELS  2U

/**
 * @brief  离线高级降噪状态。
 */
typedef struct
{
    arm_rfft_fast_instance_f32 fft; /* CMSIS-DSP 实数 FFT 实例。 */

    float32_t window[AUDIO_DENOISE_ADVANCED_FFT_SIZE];
    float32_t fft_input[AUDIO_DENOISE_ADVANCED_FFT_SIZE];
    float32_t fft_output[AUDIO_DENOISE_ADVANCED_FFT_SIZE];

    float32_t previous_input[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                            [AUDIO_DENOISE_ADVANCED_HOP_SIZE];
    float32_t overlap_output[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                            [AUDIO_DENOISE_ADVANCED_HOP_SIZE];

    /*
     * 第一遍分析时 clean_power 暂作平滑观测功率，noise_power 保存逐频点最小值；
     * 第二遍处理时 clean_power 改为上一帧的语音功率估计。
     */
    float32_t noise_power[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                         [AUDIO_DENOISE_ADVANCED_BIN_COUNT];
    float32_t clean_power[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                         [AUDIO_DENOISE_ADVANCED_BIN_COUNT];
    float32_t gain_state[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                        [AUDIO_DENOISE_ADVANCED_BIN_COUNT];
    float32_t target_gain[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                         [AUDIO_DENOISE_ADVANCED_BIN_COUNT];
    float32_t speech_probability[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS]
                                [AUDIO_DENOISE_ADVANCED_BIN_COUNT];

    uint32_t analysis_frame_count;
    uint8_t channels;
    uint8_t noise_initialized[AUDIO_DENOISE_ADVANCED_MAX_CHANNELS];
    uint8_t noise_model_ready;
} audio_voice_denoise_advanced_t;

/**
 * @brief  初始化离线高级降噪状态。
 * @param  denoise  : 算法状态。
 * @param  channels : 声道数，不能超过 AUDIO_DENOISE_ADVANCED_MAX_CHANNELS。
 */
void audio_voice_denoise_advanced_init(
    audio_voice_denoise_advanced_t *denoise,
    uint8_t channels);

/**
 * @brief  开始第一遍整段录音噪声分析。
 * @param  denoise : 已初始化的算法状态。
 */
void audio_voice_denoise_advanced_analysis_start(
    audio_voice_denoise_advanced_t *denoise);

/**
 * @brief  分析一个 256 帧 PCM 块，只更新噪声模型，不产生输出。
 * @param  denoise     : 算法状态。
 * @param  input       : 双声道交错排列的 16 位 PCM。
 * @param  frame_count : 每声道帧数，必须等于 AUDIO_DENOISE_ADVANCED_HOP_SIZE。
 */
void audio_voice_denoise_advanced_analyze(
    audio_voice_denoise_advanced_t *denoise,
    const int16_t *input,
    uint32_t frame_count);

/**
 * @brief  结束第一遍分析并冻结初始噪声模型。
 * @retval 1 表示至少分析过一个有效块；0 表示没有可用数据。
 */
uint8_t audio_voice_denoise_advanced_analysis_finish(
    audio_voice_denoise_advanced_t *denoise);

/**
 * @brief  第二遍处理一个 256 帧 PCM 块。
 * @param  denoise     : 已完成第一遍分析的状态。
 * @param  input       : 原始双声道交错 PCM。
 * @param  output      : 降噪后的双声道交错 PCM。
 * @param  frame_count : 每声道帧数，必须等于 AUDIO_DENOISE_ADVANCED_HOP_SIZE。
 */
void audio_voice_denoise_advanced_process(
    audio_voice_denoise_advanced_t *denoise,
    const int16_t *input,
    int16_t *output,
    uint32_t frame_count);

#endif
