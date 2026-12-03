/**
 ****************************************************************************************************
 * @file        audio_voice_filter.c
 * @brief       常开的语音频带滤波功能。
 *
 * @details
 * 处理顺序：
 *   80 Hz 二阶高通 -> 50 Hz 二阶陷波 -> 8 kHz 二阶低通。
 *
 * 滤波器使用 RBJ Audio EQ Cookbook 系数设计，运行时只进行二阶 IIR 运算。
 * IIR：Infinite Impulse Response，无限冲激响应滤波器。
 * Q：品质因数，数值越大，谐振或陷波越窄。
 ****************************************************************************************************
 */

#include <math.h>

#include "./APP/audio_voice_filter.h"

#define AUDIO_FILTER_PI             3.14159265358979323846f
#define AUDIO_FILTER_HIGHPASS_HZ    80.0f
#define AUDIO_FILTER_NOTCH_HZ       50.0f
#define AUDIO_FILTER_LOWPASS_HZ     8000.0f
#define AUDIO_FILTER_Q              0.70710678f
#define AUDIO_FILTER_NOTCH_Q        20.0f
#define AUDIO_FILTER_FULL_SCALE     32768.0f

/**
 * @brief  清零单个滤波器的延迟状态。
 */
static void audio_voice_biquad_reset(audio_voice_biquad_t *section)
{
    /* 清空历史项，防止残留采样影响下一段音频。 */
    section->z1 = 0.0f;
    section->z2 = 0.0f;
}

/**
 * @brief  按 RBJ 公式设计二阶高通滤波器。
 */
static void audio_voice_biquad_highpass(audio_voice_biquad_t *section,
                                        float sample_rate,
                                        float cutoff_hz,
                                        float q)
{
    /* 高通去直流和低频隆隆声，并保留语音主要频段。 */
    float omega = 2.0f * AUDIO_FILTER_PI * cutoff_hz / sample_rate;
    float cosine = cosf(omega);
    float alpha = sinf(omega) / (2.0f * q);
    float a0 = 1.0f + alpha;

    section->b0 = (1.0f + cosine) * 0.5f / a0;
    section->b1 = -(1.0f + cosine) / a0;
    section->b2 = section->b0;
    section->a1 = -2.0f * cosine / a0;
    section->a2 = (1.0f - alpha) / a0;
    audio_voice_biquad_reset(section);
}

/**
 * @brief  按 RBJ 公式设计二阶窄带陷波器。
 */
static void audio_voice_biquad_notch(audio_voice_biquad_t *section,
                                     float sample_rate,
                                     float center_hz,
                                     float q)
{
    /* 窄带陷波用于抑制 50 Hz 交流电源干扰。 */
    float omega = 2.0f * AUDIO_FILTER_PI * center_hz / sample_rate;
    float cosine = cosf(omega);
    float alpha = sinf(omega) / (2.0f * q);
    float a0 = 1.0f + alpha;

    section->b0 = 1.0f / a0;
    section->b1 = -2.0f * cosine / a0;
    section->b2 = section->b0;
    section->a1 = section->b1;
    section->a2 = (1.0f - alpha) / a0;
    audio_voice_biquad_reset(section);
}

/**
 * @brief  按 RBJ 公式设计二阶低通滤波器。
 */
static void audio_voice_biquad_lowpass(audio_voice_biquad_t *section,
                                       float sample_rate,
                                       float cutoff_hz,
                                       float q)
{
    /* 低通抑制语音频带以上的高频噪声。 */
    float omega = 2.0f * AUDIO_FILTER_PI * cutoff_hz / sample_rate;
    float cosine = cosf(omega);
    float alpha = sinf(omega) / (2.0f * q);
    float one_minus_cosine = 1.0f - cosine;
    float a0 = 1.0f + alpha;

    section->b0 = one_minus_cosine * 0.5f / a0;
    section->b1 = one_minus_cosine / a0;
    section->b2 = section->b0;
    section->a1 = -2.0f * cosine / a0;
    section->a2 = (1.0f - alpha) / a0;
    audio_voice_biquad_reset(section);
}

/**
 * @brief  执行一个二阶 IIR 滤波节，使用转置直接 II 型结构。
 */
static float audio_voice_biquad_process(audio_voice_biquad_t *section, float input)
{
    /* 转置直接 II 型二阶滤波，只需 z1、z2 两个历史状态。 */
    float output = section->b0 * input + section->z1;

    section->z1 = section->b1 * input - section->a1 * output + section->z2;
    section->z2 = section->b2 * input - section->a2 * output;
    return output;
}

/**
 * @brief  初始化所有声道的滤波器系数和状态。
 */
void audio_voice_filter_init(audio_voice_filter_t *filter,
                             uint32_t sample_rate,
                             uint8_t channels)
{
    /* 每个声道独立保存三组 IIR 状态，左右声道互不污染。 */
    uint8_t channel;
    float sample_rate_hz = (float)sample_rate;

    filter->channels = channels;

    for (channel = 0U; channel < channels; channel++)
    {
        audio_voice_biquad_highpass(
            &filter->sections[channel][0],
            sample_rate_hz,
            AUDIO_FILTER_HIGHPASS_HZ,
            AUDIO_FILTER_Q);
        audio_voice_biquad_notch(
            &filter->sections[channel][1],
            sample_rate_hz,
            AUDIO_FILTER_NOTCH_HZ,
            AUDIO_FILTER_NOTCH_Q);
        audio_voice_biquad_lowpass(
            &filter->sections[channel][2],
            sample_rate_hz,
            AUDIO_FILTER_LOWPASS_HZ,
            AUDIO_FILTER_Q);
    }
}

/**
 * @brief  对交错 16 位 PCM 分别处理每个声道的三级滤波器。
 */
void audio_voice_filter_process(audio_voice_filter_t *filter,
                                const int16_t *input,
                                int16_t *output,
                                uint32_t frame_count)
{
    uint32_t frame;
    uint8_t channel;

    /* PCM 按 L、R、L、R 交错，先拆分声道再依次执行三级滤波。 */
    for (frame = 0U; frame < frame_count; frame++)
    {
        for (channel = 0U; channel < filter->channels; channel++)
        {
            uint32_t index = frame * filter->channels + channel;
            /* 归一化到 [-1, 1) 后执行浮点 IIR，最后再恢复 int16 范围。 */
            float sample = (float)input[index] / AUDIO_FILTER_FULL_SCALE;
            uint8_t stage;

            for (stage = 0U; stage < AUDIO_VOICE_FILTER_STAGE_COUNT; stage++)
            {
                sample = audio_voice_biquad_process(
                    &filter->sections[channel][stage],
                    sample);
            }

            sample *= AUDIO_FILTER_FULL_SCALE;
            sample += (sample >= 0.0f) ? 0.5f : -0.5f;

            if (sample > 32767.0f)
            {
                sample = 32767.0f;
            }
            else if (sample < -32768.0f)
            {
                sample = -32768.0f;
            }

            output[index] = (int16_t)sample;
        }
    }
}
