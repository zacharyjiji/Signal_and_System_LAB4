/**
 ****************************************************************************************************
 * @file        audio_pipeline.c
 * @brief       实时降噪和小黄人变声处理顺序。
 *
 * @details
 * 两个阶段都保持“int16_t 交错 PCM 输入、int16_t 交错 PCM 输出”的统一接口。
 * 算法模块只处理数据，不读取按键、不访问 I2S 或 SD 卡。
 ****************************************************************************************************
 */

#include "./APP/audio_pipeline.h"

void audio_pipeline_init(audio_pipeline_t *pipeline,
                         uint32_t sample_rate,
                         uint8_t channels,
                         uint8_t denoise_enabled,
                         uint8_t voice_effect_enabled)
{
    /* 初始化所有算法状态，再保存本会话是否启用各效果。 */
    audio_voice_denoise_init(&pipeline->denoise, channels);
    audio_voice_minion_init(&pipeline->minion, sample_rate, channels);
    pipeline->denoise_enabled = denoise_enabled ? 1U : 0U;
    pipeline->voice_effect_enabled = voice_effect_enabled ? 1U : 0U;
}

void audio_pipeline_set_denoise(audio_pipeline_t *pipeline, uint8_t enabled)
{
    /* 开关值由音频块边界读取，避免算法正在执行时立即切换状态。 */
    pipeline->denoise_enabled = enabled ? 1U : 0U;
}

void audio_pipeline_set_voice_effect(audio_pipeline_t *pipeline,
                                     uint8_t enabled)
{
    uint8_t next_enabled = enabled ? 1U : 0U;

    /* 从关闭切到开启时清空旧环形缓冲，防止输出上一次停用前的历史声音。 */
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
        /* 第一阶段：频域自适应降噪。 */
        audio_voice_denoise_process(
            &pipeline->denoise,
            current,
            output,
            frame_count);
        current = output;
    }

    if (pipeline->voice_effect_enabled)
    {
        /* 第二阶段：在降噪结果上执行双读头变调。 */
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
        /* 未启用变声但启用了降噪时，把中间结果复制到最终输出块。 */
        uint32_t sample;
        uint32_t sample_count = frame_count * channels;

        for (sample = 0U; sample < sample_count; sample++)
        {
            output[sample] = current[sample];
        }
    }
}
