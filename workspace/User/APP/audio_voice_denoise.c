/**
 ****************************************************************************************************
 * @file        audio_voice_denoise.c
 * @brief       基于重叠 FFT 和自适应噪声估计的单麦克风降噪。
 *
 * @details
 * 每个声道使用 512 点实数 FFT（Fast Fourier Transform，快速傅里叶变换）、
 * 256 帧跳步和 Hann 窗。算法持续估计每个频点的背景噪声功率，并使用类似
 * 判决引导维纳增益抑制稳定噪声。处理结果通过重叠相加恢复时域 PCM。
 *
 * PCM：Pulse Code Modulation，脉冲编码调制，本项目为 16 位有符号采样。
 * SNR：Signal-to-Noise Ratio，信噪比。
 ****************************************************************************************************
 */

#include <math.h>
#include <string.h>

#include "./APP/audio_voice_denoise.h"

#define AUDIO_DENOISE_PI                3.14159265358979323846f
#define AUDIO_DENOISE_FULL_SCALE        32768.0f
#define AUDIO_DENOISE_POWER_EPSILON     1.0e-12f

#define AUDIO_DENOISE_NOISE_FALL        0.25f
#define AUDIO_DENOISE_NOISE_RISE        0.002f
#define AUDIO_DENOISE_PRIOR_WEIGHT      0.98f
#define AUDIO_DENOISE_GAIN_SMOOTH       0.65f
#define AUDIO_DENOISE_GAIN_FLOOR        0.08f

/**
 * @brief  计算单个频点的自适应增益。
 * @param  denoise : 降噪状态。
 * @param  channel : 声道号。
 * @param  bin     : 频点号。
 * @param  power   : 当前频点功率。
 */
static float32_t audio_voice_denoise_gain(audio_voice_denoise_t *denoise,
                                          uint8_t channel,
                                          uint32_t bin,
                                          float32_t power)
{
    float32_t posterior_snr;
    float32_t prior_snr;
    float32_t gain;

    if (denoise->noise_initialized[channel] == 0U)
    {
        /* 第一帧先把当前频谱当作初始噪声模型，并保持原始增益。 */
        denoise->noise_power[channel][bin] = power;
        denoise->clean_power[channel][bin] = power;
        denoise->gain_state[channel][bin] = 1.0f;
        return 1.0f;
    }

    /*
     * 输入功率下降时较快跟踪噪声，功率上升时缓慢更新，
     * 避免把突然出现的人声误当作背景噪声。
     */
    if (power < denoise->noise_power[channel][bin])
    {
        denoise->noise_power[channel][bin] =
            denoise->noise_power[channel][bin] * (1.0f - AUDIO_DENOISE_NOISE_FALL)
            + power * AUDIO_DENOISE_NOISE_FALL;
    }
    else
    {
        denoise->noise_power[channel][bin] =
            denoise->noise_power[channel][bin] * (1.0f - AUDIO_DENOISE_NOISE_RISE)
            + power * AUDIO_DENOISE_NOISE_RISE;
    }

    /* 后验 SNR 使用当前功率与噪声估计，先验 SNR 使用上一帧残留语音功率。 */
    posterior_snr =
        power / (denoise->noise_power[channel][bin] + AUDIO_DENOISE_POWER_EPSILON);

    prior_snr =
        AUDIO_DENOISE_PRIOR_WEIGHT
        * (denoise->clean_power[channel][bin]
           / (denoise->noise_power[channel][bin] + AUDIO_DENOISE_POWER_EPSILON))
        + (1.0f - AUDIO_DENOISE_PRIOR_WEIGHT)
        * fmaxf(posterior_snr - 1.0f, 0.0f);

    /* 维纳增益越接近 1 越保留原声，越接近 0 越强烈抑制该频点。 */
    gain = prior_snr / (1.0f + prior_snr);
    gain = fmaxf(gain, AUDIO_DENOISE_GAIN_FLOOR);
    gain =
        denoise->gain_state[channel][bin] * AUDIO_DENOISE_GAIN_SMOOTH
        + gain * (1.0f - AUDIO_DENOISE_GAIN_SMOOTH);

    denoise->gain_state[channel][bin] = gain;
    denoise->clean_power[channel][bin] = gain * gain * power;
    return gain;
}

/**
 * @brief  对 RFFT 打包频谱应用自适应频域增益。
 */
static void audio_voice_denoise_spectrum(audio_voice_denoise_t *denoise,
                                         uint8_t channel)
{
    uint32_t bin;
    float32_t real_value;
    float32_t imag_value;
    float32_t power;
    float32_t gain;

    /* CMSIS 实数 FFT 的索引 0 是直流分量，直接按功率计算增益。 */
    real_value = denoise->fft_output[0];
    power = real_value * real_value;
    gain = audio_voice_denoise_gain(denoise, channel, 0U, power);
    denoise->fft_output[0] = real_value * gain;

    /* 索引 1 对应 Nyquist 频率，即采样率的一半。 */
    real_value = denoise->fft_output[1];
    power = real_value * real_value;
    gain = audio_voice_denoise_gain(
        denoise,
        channel,
        AUDIO_DENOISE_BIN_COUNT - 1U,
        power);
    denoise->fft_output[1] = real_value * gain;

    /* 中间频点以复数形式交错存放：实部、虚部、实部、虚部。 */
    for (bin = 1U; bin < AUDIO_DENOISE_FFT_SIZE / 2U; bin++)
    {
        uint32_t index = bin * 2U;

        real_value = denoise->fft_output[index];
        imag_value = denoise->fft_output[index + 1U];
        power = real_value * real_value + imag_value * imag_value;
        gain = audio_voice_denoise_gain(denoise, channel, bin, power);

        denoise->fft_output[index] = real_value * gain;
        denoise->fft_output[index + 1U] = imag_value * gain;
    }

    denoise->noise_initialized[channel] = 1U;
}

/**
 * @brief  初始化窗口、FFT 和自适应状态。
 */
void audio_voice_denoise_init(audio_voice_denoise_t *denoise,
                              uint8_t channels)
{
    uint32_t sample;
    uint8_t channel;
    float32_t frequency_scale =
        2.0f * AUDIO_DENOISE_PI / (float32_t)AUDIO_DENOISE_FFT_SIZE;

    (void)arm_rfft_fast_init_f32(&denoise->fft, AUDIO_DENOISE_FFT_SIZE);

    memset(denoise->previous_input, 0, sizeof(denoise->previous_input));
    memset(denoise->overlap_output, 0, sizeof(denoise->overlap_output));
    memset(denoise->noise_power, 0, sizeof(denoise->noise_power));
    memset(denoise->clean_power, 0, sizeof(denoise->clean_power));
    memset(denoise->gain_state, 0, sizeof(denoise->gain_state));
    memset(denoise->noise_initialized, 0, sizeof(denoise->noise_initialized));

    denoise->channels = channels;

    /* 预先生成 Hann 窗，降低频谱泄漏，避免窗口边缘突变产生额外频率成分。 */
    for (sample = 0U; sample < AUDIO_DENOISE_FFT_SIZE; sample++)
    {
        denoise->window[sample] =
            0.5f - 0.5f * cosf(frequency_scale * (float32_t)sample);
    }

    for (channel = 0U; channel < channels; channel++)
    {
        for (sample = 0U; sample < AUDIO_DENOISE_BIN_COUNT; sample++)
        {
            denoise->gain_state[channel][sample] = 1.0f;
        }
    }
}

/**
 * @brief  对一个 256 帧 PCM 块执行分声道频谱降噪和重叠相加。
 */
void audio_voice_denoise_process(audio_voice_denoise_t *denoise,
                                 const int16_t *input,
                                 int16_t *output,
                                 uint32_t frame_count)
{
    uint32_t frame;
    uint8_t channel;

    if (frame_count != AUDIO_DENOISE_HOP_SIZE)
    {
        memmove(output, input, frame_count * denoise->channels * sizeof(int16_t));
        return;
    }

    /* 双声道独立估计噪声和增益。 */
    for (channel = 0U; channel < denoise->channels; channel++)
    {
        /*
         * 当前 256 帧与新输入共同组成 512 点窗口：
         * 前半使用上一块输入，后半使用当前块输入。
         */
        for (frame = 0U; frame < AUDIO_DENOISE_HOP_SIZE; frame++)
        {
            uint32_t index = frame * denoise->channels + channel;
            float32_t current =
                (float32_t)input[index] / AUDIO_DENOISE_FULL_SCALE;

            denoise->fft_input[frame] =
                denoise->previous_input[channel][frame] * denoise->window[frame];
            denoise->previous_input[channel][frame] = current;
            denoise->fft_input[frame + AUDIO_DENOISE_HOP_SIZE] =
                current * denoise->window[frame + AUDIO_DENOISE_HOP_SIZE];
        }

        /* 时域 -> 频域，随后按频点抑制噪声。 */
        arm_rfft_fast_f32(
            &denoise->fft,
            denoise->fft_input,
            denoise->fft_output,
            0U);

        audio_voice_denoise_spectrum(denoise, channel);

        /* 频域 -> 时域，逆 FFT 的结果仍为加窗音频。 */
        arm_rfft_fast_f32(
            &denoise->fft,
            denoise->fft_output,
            denoise->fft_input,
            1U);

        /*
         * 重叠相加 OLA（Overlap-Add）：当前块前半与上一块后半叠加，
         * 并保存当前块后半供下一块继续使用。
         */
        for (frame = 0U; frame < AUDIO_DENOISE_HOP_SIZE; frame++)
        {
            uint32_t index = frame * denoise->channels + channel;
            float32_t mixed =
                denoise->overlap_output[channel][frame] + denoise->fft_input[frame];

            denoise->overlap_output[channel][frame] =
                denoise->fft_input[frame + AUDIO_DENOISE_HOP_SIZE];

            mixed *= AUDIO_DENOISE_FULL_SCALE;
            mixed += (mixed >= 0.0f) ? 0.5f : -0.5f;

            if (mixed > 32767.0f)
            {
                mixed = 32767.0f;
            }
            else if (mixed < -32768.0f)
            {
                mixed = -32768.0f;
            }

            output[index] = (int16_t)mixed;
        }
    }
}
