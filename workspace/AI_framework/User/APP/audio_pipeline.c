/**
 ****************************************************************************************************
 * @file        audio_pipeline.c
 * @brief       实时降噪和小黄人变声处理顺序。
 ****************************************************************************************************
 */

#include "./APP/audio_pipeline.h"

void audio_pipeline_init(audio_pipeline_t *pipeline,
                         uint32_t sample_rate,
                         uint8_t channels,
                         uint8_t denoise_enabled,
                         uint8_t voice_effect_enabled)
{
    audio_voice_denoise_init(&pipeline->denoise, channels);
    audio_voice_minion_init(&pipeline->minion, sample_rate, channels);
    pipeline->denoise_enabled = denoise_enabled ? 1U : 0U;
    pipeline->voice_effect_enabled = voice_effect_enabled ? 1U : 0U;
}

void audio_pipeline_set_denoise(audio_pipeline_t *pipeline, uint8_t enabled)
{
    pipeline->denoise_enabled = enabled ? 1U : 0U;
}

void audio_pipeline_set_voice_effect(audio_pipeline_t *pipeline,
                                     uint8_t enabled)
{
    uint8_t next_enabled = enabled ? 1U : 0U;

    if (next_enabled && !pipeline->voice_effect_enabled)
    {
        audio_voice_minion_reset(&pipeline->minion);
    }

    pipeline->voice_effect_enabled = next_enabled;
}

void audio_pipeline_process(audio_pipeline_t *pipeline,
                            const int16_t *input,
                            int16_t *output,
                            uint32_t frame_count,
                            uint8_t channels)
{
    const int16_t *current = input;

    if (pipeline->denoise_enabled)
    {
        audio_voice_denoise_process(
            &pipeline->denoise,
            current,
            output,
            frame_count);
        current = output;
    }

    if (pipeline->voice_effect_enabled)
    {
        /*
         * 原机器人算法调用已停用，保留源码用于算法对照：
         * audio_voice_robot_process(
         *     &pipeline->robot,
         *     current,
         *     output,
         *     frame_count,
         *     channels);
         */
        audio_voice_minion_process(
            &pipeline->minion,
            current,
            output,
            frame_count,
            channels);
    }
    else if (current != output)
    {
        uint32_t sample;
        uint32_t sample_count = frame_count * channels;

        for (sample = 0U; sample < sample_count; sample++)
        {
            output[sample] = current[sample];
        }
    }
}
