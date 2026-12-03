/**
 ****************************************************************************************************
 * @file        audio_offline_pipeline.c
 * @brief       离线高级降噪与小黄人变声的固定顺序编排。
 *
 * @details
 * 第一遍由 audio_voice_denoise_advanced 扫描原始 PCM 并建立噪声模型；
 * 第二遍固定按“高级降噪 -> 可选小黄人变声”执行。算法模块不访问文件系统。
 ****************************************************************************************************
 */

#include "./APP/audio_offline_pipeline.h"

void audio_offline_pipeline_init(audio_offline_pipeline_t *pipeline,
                                 uint32_t sample_rate,
                                 uint8_t channels,
                                 uint8_t voice_effect_enabled)
{
    audio_voice_denoise_advanced_init(&pipeline->denoise, channels);
    audio_voice_minion_init(&pipeline->minion, sample_rate, channels);
    pipeline->channels = channels;
    pipeline->voice_effect_enabled =
        voice_effect_enabled ? 1U : 0U;
}

void audio_offline_pipeline_analysis_start(
    audio_offline_pipeline_t *pipeline)
{
    audio_voice_denoise_advanced_analysis_start(&pipeline->denoise);
}

void audio_offline_pipeline_analyze(audio_offline_pipeline_t *pipeline,
                                    const int16_t *input,
                                    uint32_t frame_count)
{
    audio_voice_denoise_advanced_analyze(
        &pipeline->denoise,
        input,
        frame_count);
}

uint8_t audio_offline_pipeline_analysis_finish(
    audio_offline_pipeline_t *pipeline)
{
    if (!audio_voice_denoise_advanced_analysis_finish(
            &pipeline->denoise))
    {
        return 0U;
    }

    /* 第一遍只更新噪声模型，不更新变声历史；第二遍开始前清空旧状态。 */
    audio_voice_minion_reset(&pipeline->minion);
    return 1U;
}

void audio_offline_pipeline_process(audio_offline_pipeline_t *pipeline,
                                    const int16_t *input,
                                    int16_t *output,
                                    uint32_t frame_count)
{
    audio_voice_denoise_advanced_process(
        &pipeline->denoise,
        input,
        output,
        frame_count);

    if (pipeline->voice_effect_enabled)
    {
        audio_voice_minion_process(
            &pipeline->minion,
            output,
            output,
            frame_count,
            pipeline->channels);
    }
}
