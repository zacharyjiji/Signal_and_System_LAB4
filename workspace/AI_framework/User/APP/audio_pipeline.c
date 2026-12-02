/**
 ****************************************************************************************************
 * @file        audio_pipeline.c
 * @brief       实时降噪和机器人变声处理顺序。
 ****************************************************************************************************
 */

#include "./APP/audio_pipeline.h"

void audio_pipeline_init(audio_pipeline_t *pipeline,
                         uint32_t sample_rate,
                         uint8_t channels,
                         uint8_t denoise_enabled,
                         uint8_t robot_enabled)
{
    audio_voice_denoise_init(&pipeline->denoise, channels);
    audio_voice_robot_init(&pipeline->robot, sample_rate);
    pipeline->denoise_enabled = denoise_enabled ? 1U : 0U;
    pipeline->robot_enabled = robot_enabled ? 1U : 0U;
}

void audio_pipeline_set_denoise(audio_pipeline_t *pipeline, uint8_t enabled)
{
    pipeline->denoise_enabled = enabled ? 1U : 0U;
}

void audio_pipeline_set_robot(audio_pipeline_t *pipeline, uint8_t enabled)
{
    pipeline->robot_enabled = enabled ? 1U : 0U;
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

    if (pipeline->robot_enabled)
    {
        audio_voice_robot_process(
            &pipeline->robot,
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
