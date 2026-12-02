/**
 ****************************************************************************************************
 * @file        audio_pipeline.h
 * @brief       实时降噪、小黄人变声和离线处理共用算法管线。
 *
 * @details
 * 管线只负责按固定顺序调用降噪和小黄人变声，不依赖按键、SD 卡、DMA 或屏幕。
 ****************************************************************************************************
 */

#ifndef __AUDIO_PIPELINE_H
#define __AUDIO_PIPELINE_H

#include "./APP/audio_voice_denoise.h"
#include "./APP/audio_voice_minion.h"

typedef struct
{
    audio_voice_denoise_t denoise;
    audio_voice_minion_t minion;
    uint8_t denoise_enabled;
    uint8_t voice_effect_enabled;
} audio_pipeline_t;

/** @brief 初始化降噪、小黄人变声及实时开关状态。 */
void audio_pipeline_init(audio_pipeline_t *pipeline,
                         uint32_t sample_rate,
                         uint8_t channels,
                         uint8_t denoise_enabled,
                         uint8_t voice_effect_enabled);

/** @brief 设置实时降噪开关。 */
void audio_pipeline_set_denoise(audio_pipeline_t *pipeline, uint8_t enabled);

/** @brief 设置实时小黄人变声开关；从关闭切到开启时清空变调历史。 */
void audio_pipeline_set_voice_effect(audio_pipeline_t *pipeline,
                                     uint8_t enabled);

/** @brief 按“降噪→小黄人变声”的顺序处理一块 PCM。 */
void audio_pipeline_process(audio_pipeline_t *pipeline,
                            const int16_t *input,
                            int16_t *output,
                            uint32_t frame_count,
                            uint8_t channels);

#endif
