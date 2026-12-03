/**
 ****************************************************************************************************
 * @file        audio_offline_pipeline.h
 * @brief       离线录音专用的“两遍高级降噪 -> 可选小黄人”处理管线。
 *
 * @details
 * 该管线只接收 PCM 块，不访问文件系统。audio_storage 负责第一遍读取原始录音、
 * 调用本模块建立噪声模型，然后重新读取原始录音并调用本模块生成高级录音。
 ****************************************************************************************************
 */

#ifndef __AUDIO_OFFLINE_PIPELINE_H
#define __AUDIO_OFFLINE_PIPELINE_H

#include <stdint.h>

#include "./APP/audio_voice_denoise_advanced.h"
#include "./APP/audio_voice_minion.h"

/**
 * @brief  离线高级处理状态。
 */
typedef struct
{
    audio_voice_denoise_advanced_t denoise; /* 两遍高级降噪状态。 */
    audio_voice_minion_t minion;            /* 小黄人变声状态。 */
    uint8_t channels;
    uint8_t voice_effect_enabled;
} audio_offline_pipeline_t;

/**
 * @brief  初始化离线高级处理管线。
 * @param  pipeline            : 管线状态。
 * @param  sample_rate         : 采样率。
 * @param  channels            : 声道数。
 * @param  voice_effect_enabled: 是否在降噪后执行小黄人变声。
 */
void audio_offline_pipeline_init(audio_offline_pipeline_t *pipeline,
                                 uint32_t sample_rate,
                                 uint8_t channels,
                                 uint8_t voice_effect_enabled);

/**
 * @brief  开始第一遍噪声分析。
 */
void audio_offline_pipeline_analysis_start(audio_offline_pipeline_t *pipeline);

/**
 * @brief  向第一遍分析送入一个 256 帧 PCM 块。
 */
void audio_offline_pipeline_analyze(audio_offline_pipeline_t *pipeline,
                                    const int16_t *input,
                                    uint32_t frame_count);

/**
 * @brief  冻结噪声模型并准备第二遍增强处理。
 * @retval 1 表示分析有效；0 表示没有可处理的 PCM。
 */
uint8_t audio_offline_pipeline_analysis_finish(
    audio_offline_pipeline_t *pipeline);

/**
 * @brief  第二遍处理一个 256 帧 PCM 块。
 */
void audio_offline_pipeline_process(audio_offline_pipeline_t *pipeline,
                                    const int16_t *input,
                                    int16_t *output,
                                    uint32_t frame_count);

#endif
