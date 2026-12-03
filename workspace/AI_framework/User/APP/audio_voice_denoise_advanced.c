/**
 ****************************************************************************************************
 * @file        audio_voice_denoise_advanced.c
 * @brief       离线录音专用的两遍高级语音降噪实现。
 *
 * @details
 * 第一遍只分析文件，不生成音频；它用平滑观测功率和逐频点最小值建立背景噪声模型。
 * 第二遍重新处理原始 PCM，根据噪声模型计算语音存在概率、先验信噪比和 Wiener 类增益，
 * 再通过时频平滑和重叠相加恢复时域信号。
 *
 * FFT：Fast Fourier Transform，快速傅里叶变换。
 * PSD：Power Spectral Density，功率谱密度。
 * SNR：Signal-to-Noise Ratio，信噪比。
 * OLA：Overlap-Add，重叠相加。
 ****************************************************************************************************
 */

#include <math.h>
#include <string.h>

#include "./APP/audio_voice_denoise_advanced.h"

#define AUDIO_DENOISE_ADVANCED_PI                 3.14159265358979323846f
#define AUDIO_DENOISE_ADVANCED_FULL_SCALE         32768.0f
#define AUDIO_DENOISE_ADVANCED_POWER_EPSILON      1.0e-12f
#define AUDIO_DENOISE_ADVANCED_MIN_VALID_POWER    1.0e-10f

/* 第一遍：平滑观测功率，并缓慢抬高最小值以允许背景噪声变强。 */
#define AUDIO_DENOISE_ADVANCED_ANALYSIS_SMOOTH    0.85f
#define AUDIO_DENOISE_ADVANCED_MIN_FALL_WEIGHT    0.25f
#define AUDIO_DENOISE_ADVANCED_MIN_RISE           0.00035f
#define AUDIO_DENOISE_ADVANCED_MODEL_MARGIN       1.10f

/* 第二遍：语音存在概率、先验信噪比和增益平滑参数。 */
#define AUDIO_DENOISE_ADVANCED_EVIDENCE_BIAS      1.35f
#define AUDIO_DENOISE_ADVANCED_PROB_SMOOTH        0.65f
#define AUDIO_DENOISE_ADVANCED_PRIOR_WEIGHT       0.96f
#define AUDIO_DENOISE_ADVANCED_GAIN_FLOOR         0.02f
#define AUDIO_DENOISE_ADVANCED_ATTACK_WEIGHT      0.75f
#define AUDIO_DENOISE_ADVANCED_RELEASE_WEIGHT     0.20f
#define AUDIO_DENOISE_ADVANCED_NOISE_UPDATE       0.002f
#define AUDIO_DENOISE_ADVANCED_PROB_LIMIT         0.9999f

static void audio_voice_denoise_advanced_process_start(
    audio_voice_denoise_advanced_t *denoise);

/**
 * @brief  将一个 256 帧 PCM 块与上一块拼成 512 点 Hann 加窗输入，并执行 RFFT。
 */
static void audio_voice_denoise_advanced_make_spectrum(
    audio_voice_denoise_advanced_t *denoise,
    const int16_t *input,
    uint8_t channel)
{
    uint32_t frame;

    for (frame = 0U; frame < AUDIO_DENOISE_ADVANCED_HOP_SIZE; frame++)
    {
        uint32_t input_index =
            frame * denoise->channels + channel;
        float32_t current =
            (float32_t)input[input_index] /
            AUDIO_DENOISE_ADVANCED_FULL_SCALE;

        denoise->fft_input[frame] =
            denoise->previous_input[channel][frame] *
            denoise->window[frame];
        denoise->previous_input[channel][frame] = current;
        denoise->fft_input[frame + AUDIO_DENOISE_ADVANCED_HOP_SIZE] =
            current *
            denoise->window[frame + AUDIO_DENOISE_ADVANCED_HOP_SIZE];
    }

    (void)arm_rfft_fast_f32(
        &denoise->fft,
        denoise->fft_input,
        denoise->fft_output,
        0U);
}

/**
 * @brief  第一遍分析时更新一个频点的背景噪声最小值。
 */
static void audio_voice_denoise_advanced_analyze_bin(
    audio_voice_denoise_advanced_t *denoise,
    uint8_t channel,
    uint32_t bin,
    float32_t power)
{
    float32_t smoothed;

    if (denoise->noise_initialized[channel] == 0U)
    {
        /* 每个声道第一帧先建立逐频点初值，后续帧再寻找更低的背景功率。 */
        denoise->noise_power[channel][bin] = power;
        denoise->clean_power[channel][bin] = power;
        return;
    }

    /*
     * clean_power 在第一遍中临时表示平滑观测功率。
     * 最小值向下更新较快、向上漂移很慢，避免一次强语音把噪声模型长期抬高。
     */
    smoothed =
        denoise->clean_power[channel][bin] *
        AUDIO_DENOISE_ADVANCED_ANALYSIS_SMOOTH +
        power *
        (1.0f - AUDIO_DENOISE_ADVANCED_ANALYSIS_SMOOTH);
    denoise->clean_power[channel][bin] = smoothed;

    /*
     * 全数字静音会让最小值接近 0；若一直保留该值，后续正常环境声会被误判为语音。
     * 因此极小值先替换为当前平滑功率，再继续执行正常最小值跟踪。
     */
    if (denoise->noise_power[channel][bin] <
        AUDIO_DENOISE_ADVANCED_MIN_VALID_POWER)
    {
        denoise->noise_power[channel][bin] = smoothed;
    }
    else if (smoothed < denoise->noise_power[channel][bin])
    {
        denoise->noise_power[channel][bin] =
            denoise->noise_power[channel][bin] *
            (1.0f - AUDIO_DENOISE_ADVANCED_MIN_FALL_WEIGHT) +
            smoothed *
            AUDIO_DENOISE_ADVANCED_MIN_FALL_WEIGHT;
    }
    else
    {
        denoise->noise_power[channel][bin] *=
            1.0f + AUDIO_DENOISE_ADVANCED_MIN_RISE;
    }
}

/**
 * @brief  第一遍分析一个声道的全部频点。
 */
static void audio_voice_denoise_advanced_analyze_spectrum(
    audio_voice_denoise_advanced_t *denoise,
    uint8_t channel)
{
    uint32_t bin;
    uint32_t index;
    float32_t real_value;
    float32_t imag_value;

    real_value = denoise->fft_output[0];
    audio_voice_denoise_advanced_analyze_bin(
        denoise,
        channel,
        0U,
        real_value * real_value);

    real_value = denoise->fft_output[1];
    audio_voice_denoise_advanced_analyze_bin(
        denoise,
        channel,
        AUDIO_DENOISE_ADVANCED_BIN_COUNT - 1U,
        real_value * real_value);

    for (bin = 1U; bin < AUDIO_DENOISE_ADVANCED_FFT_SIZE / 2U; bin++)
    {
        index = bin * 2U;
        real_value = denoise->fft_output[index];
        imag_value = denoise->fft_output[index + 1U];
        audio_voice_denoise_advanced_analyze_bin(
            denoise,
            channel,
            bin,
            real_value * real_value + imag_value * imag_value);
    }

    denoise->noise_initialized[channel] = 1U;
}

/**
 * @brief  第二遍计算一个频点的语音存在概率和 Wiener 类目标增益。
 */
static float32_t audio_voice_denoise_advanced_target_gain(
    audio_voice_denoise_advanced_t *denoise,
    uint8_t channel,
    uint32_t bin,
    float32_t power)
{
    float32_t posterior_snr;
    float32_t speech_evidence;
    float32_t probability;
    float32_t prior_snr;
    float32_t wiener_gain;
    float32_t target_gain;
    float32_t previous_gain;

    posterior_snr =
        power /
        (denoise->noise_power[channel][bin] +
         AUDIO_DENOISE_ADVANCED_POWER_EPSILON);

    /*
     * 这里使用“超过噪声基线的比例”作为语音证据，避免引入 exp/log。
     * 当后验 SNR 接近 1 时证据接近 0；语音明显高于噪声时证据逐步升高。
     */
    if (posterior_snr > AUDIO_DENOISE_ADVANCED_EVIDENCE_BIAS)
    {
        speech_evidence =
            (posterior_snr - AUDIO_DENOISE_ADVANCED_EVIDENCE_BIAS) /
            (posterior_snr + AUDIO_DENOISE_ADVANCED_EVIDENCE_BIAS);
    }
    else
    {
        speech_evidence = 0.0f;
    }

    probability =
        denoise->speech_probability[channel][bin] *
        AUDIO_DENOISE_ADVANCED_PROB_SMOOTH +
        speech_evidence *
        (1.0f - AUDIO_DENOISE_ADVANCED_PROB_SMOOTH);
    if (probability > AUDIO_DENOISE_ADVANCED_PROB_LIMIT)
    {
        probability = AUDIO_DENOISE_ADVANCED_PROB_LIMIT;
    }
    denoise->speech_probability[channel][bin] = probability;

    /* 先验 SNR 使用上一帧估计和当前后验 SNR，降低孤立频点的增益跳动。 */
    prior_snr =
        AUDIO_DENOISE_ADVANCED_PRIOR_WEIGHT *
        (denoise->clean_power[channel][bin] /
         (denoise->noise_power[channel][bin] +
          AUDIO_DENOISE_ADVANCED_POWER_EPSILON)) +
        (1.0f - AUDIO_DENOISE_ADVANCED_PRIOR_WEIGHT) *
        fmaxf(posterior_snr - 1.0f, 0.0f);

    wiener_gain = prior_snr / (1.0f + prior_snr);
    target_gain = wiener_gain * (0.05f + 0.95f * probability);

    if (target_gain < AUDIO_DENOISE_ADVANCED_GAIN_FLOOR)
    {
        target_gain = AUDIO_DENOISE_ADVANCED_GAIN_FLOOR;
    }
    else if (target_gain > 1.0f)
    {
        target_gain = 1.0f;
    }

    /*
     * 语音起音时快速打开增益，语音结束后缓慢回落，减少“抽气”和截断感。
     */
    previous_gain = denoise->gain_state[channel][bin];
    if (target_gain > previous_gain)
    {
        target_gain =
            previous_gain *
            (1.0f - AUDIO_DENOISE_ADVANCED_ATTACK_WEIGHT) +
            target_gain *
            AUDIO_DENOISE_ADVANCED_ATTACK_WEIGHT;
    }
    else
    {
        target_gain =
            previous_gain *
            (1.0f - AUDIO_DENOISE_ADVANCED_RELEASE_WEIGHT) +
            target_gain *
            AUDIO_DENOISE_ADVANCED_RELEASE_WEIGHT;
    }

    /*
     * 低语音概率帧继续微调噪声模型，使第二遍也能适应录音中的缓慢背景变化。
     */
    if ((probability < 0.12f) && (speech_evidence < 0.05f))
    {
        denoise->noise_power[channel][bin] =
            denoise->noise_power[channel][bin] *
            (1.0f - AUDIO_DENOISE_ADVANCED_NOISE_UPDATE) +
            power *
            AUDIO_DENOISE_ADVANCED_NOISE_UPDATE;
    }

    return target_gain;
}

/**
 * @brief  第二遍计算并应用一个声道的全部频点增益。
 */
static void audio_voice_denoise_advanced_process_spectrum(
    audio_voice_denoise_advanced_t *denoise,
    uint8_t channel)
{
    uint32_t bin;
    uint32_t index;
    float32_t real_value;
    float32_t imag_value;
    float32_t power;

    real_value = denoise->fft_output[0];
    power = real_value * real_value;
    denoise->target_gain[channel][0] =
        audio_voice_denoise_advanced_target_gain(
            denoise,
            channel,
            0U,
            power);

    real_value = denoise->fft_output[1];
    power = real_value * real_value;
    denoise->target_gain[channel]
                       [AUDIO_DENOISE_ADVANCED_BIN_COUNT - 1U] =
        audio_voice_denoise_advanced_target_gain(
            denoise,
            channel,
            AUDIO_DENOISE_ADVANCED_BIN_COUNT - 1U,
            power);

    for (bin = 1U; bin < AUDIO_DENOISE_ADVANCED_FFT_SIZE / 2U; bin++)
    {
        index = bin * 2U;
        real_value = denoise->fft_output[index];
        imag_value = denoise->fft_output[index + 1U];
        power = real_value * real_value + imag_value * imag_value;
        denoise->target_gain[channel][bin] =
            audio_voice_denoise_advanced_target_gain(
                denoise,
                channel,
                bin,
                power);
    }

    /* 相邻频点做 1:2:1 平滑，降低随机增益变化造成的音乐噪声。 */
    for (bin = 0U; bin < AUDIO_DENOISE_ADVANCED_BIN_COUNT; bin++)
    {
        uint32_t previous_bin =
            (bin == 0U) ? 0U : (bin - 1U);
        uint32_t next_bin =
            (bin + 1U < AUDIO_DENOISE_ADVANCED_BIN_COUNT)
            ? (bin + 1U)
            : bin;
        float32_t smooth_gain;

        smooth_gain =
            denoise->target_gain[channel][previous_bin] * 0.25f +
            denoise->target_gain[channel][bin] * 0.50f +
            denoise->target_gain[channel][next_bin] * 0.25f;
        if (smooth_gain < AUDIO_DENOISE_ADVANCED_GAIN_FLOOR)
        {
            smooth_gain = AUDIO_DENOISE_ADVANCED_GAIN_FLOOR;
        }

        if (bin == 0U)
        {
            power = denoise->fft_output[0] *
                    denoise->fft_output[0];
            denoise->fft_output[0] *= smooth_gain;
        }
        else if (bin == AUDIO_DENOISE_ADVANCED_BIN_COUNT - 1U)
        {
            power = denoise->fft_output[1] *
                    denoise->fft_output[1];
            denoise->fft_output[1] *= smooth_gain;
        }
        else
        {
            index = bin * 2U;
            power =
                denoise->fft_output[index] *
                denoise->fft_output[index] +
                denoise->fft_output[index + 1U] *
                denoise->fft_output[index + 1U];
            denoise->fft_output[index] *= smooth_gain;
            denoise->fft_output[index + 1U] *= smooth_gain;
        }

        denoise->gain_state[channel][bin] = smooth_gain;
        denoise->clean_power[channel][bin] =
            smooth_gain * smooth_gain * power;
    }
}

/**
 * @brief  将频域结果逆变换并重叠相加为 256 帧双声道 PCM。
 */
static void audio_voice_denoise_advanced_synthesis(
    audio_voice_denoise_advanced_t *denoise,
    int16_t *output,
    uint8_t channel)
{
    uint32_t frame;

    (void)arm_rfft_fast_f32(
        &denoise->fft,
        denoise->fft_output,
        denoise->fft_input,
        1U);

    for (frame = 0U; frame < AUDIO_DENOISE_ADVANCED_HOP_SIZE; frame++)
    {
        uint32_t output_index =
            frame * denoise->channels + channel;
        float32_t mixed =
            denoise->overlap_output[channel][frame] +
            denoise->fft_input[frame];

        denoise->overlap_output[channel][frame] =
            denoise->fft_input[frame + AUDIO_DENOISE_ADVANCED_HOP_SIZE];

        mixed *= AUDIO_DENOISE_ADVANCED_FULL_SCALE;
        mixed += (mixed >= 0.0f) ? 0.5f : -0.5f;

        if (mixed > 32767.0f)
        {
            mixed = 32767.0f;
        }
        else if (mixed < -32768.0f)
        {
            mixed = -32768.0f;
        }

        output[output_index] = (int16_t)mixed;
    }
}

void audio_voice_denoise_advanced_init(
    audio_voice_denoise_advanced_t *denoise,
    uint8_t channels)
{
    uint32_t sample;
    uint8_t channel;
    float32_t frequency_scale =
        2.0f * AUDIO_DENOISE_ADVANCED_PI /
        (float32_t)AUDIO_DENOISE_ADVANCED_FFT_SIZE;

    memset(denoise, 0, sizeof(audio_voice_denoise_advanced_t));
    (void)arm_rfft_fast_init_f32(
        &denoise->fft,
        AUDIO_DENOISE_ADVANCED_FFT_SIZE);

    denoise->channels = channels;

    /* 预生成 Hann 窗，减少每帧重复计算三角函数。 */
    for (sample = 0U;
         sample < AUDIO_DENOISE_ADVANCED_FFT_SIZE;
         sample++)
    {
        denoise->window[sample] =
            0.5f - 0.5f * cosf(frequency_scale * (float32_t)sample);
    }

    for (channel = 0U; channel < channels; channel++)
    {
        for (sample = 0U;
             sample < AUDIO_DENOISE_ADVANCED_BIN_COUNT;
             sample++)
        {
            denoise->gain_state[channel][sample] = 1.0f;
            denoise->target_gain[channel][sample] = 1.0f;
        }
    }
}

void audio_voice_denoise_advanced_analysis_start(
    audio_voice_denoise_advanced_t *denoise)
{
    memset(denoise->previous_input,
           0,
           sizeof(denoise->previous_input));
    memset(denoise->overlap_output,
           0,
           sizeof(denoise->overlap_output));
    memset(denoise->noise_power,
           0,
           sizeof(denoise->noise_power));
    memset(denoise->clean_power,
           0,
           sizeof(denoise->clean_power));
    memset(denoise->noise_initialized,
           0,
           sizeof(denoise->noise_initialized));
    denoise->analysis_frame_count = 0U;
    denoise->noise_model_ready = 0U;
}

void audio_voice_denoise_advanced_analyze(
    audio_voice_denoise_advanced_t *denoise,
    const int16_t *input,
    uint32_t frame_count)
{
    uint8_t channel;

    if (frame_count != AUDIO_DENOISE_ADVANCED_HOP_SIZE)
    {
        return;
    }

    for (channel = 0U; channel < denoise->channels; channel++)
    {
        audio_voice_denoise_advanced_make_spectrum(
            denoise,
            input,
            channel);
        audio_voice_denoise_advanced_analyze_spectrum(
            denoise,
            channel);
    }

    denoise->analysis_frame_count++;
}

uint8_t audio_voice_denoise_advanced_analysis_finish(
    audio_voice_denoise_advanced_t *denoise)
{
    uint8_t channel;
    uint32_t bin;

    if ((denoise->channels == 0U) ||
        (denoise->channels > AUDIO_DENOISE_ADVANCED_MAX_CHANNELS) ||
        (denoise->analysis_frame_count == 0U))
    {
        return 0U;
    }

    /*
     * 最小值是背景噪声的下包络，略加安全余量可避免过减后把正常语音压低。
     */
    for (channel = 0U; channel < denoise->channels; channel++)
    {
        for (bin = 0U;
             bin < AUDIO_DENOISE_ADVANCED_BIN_COUNT;
             bin++)
        {
            denoise->noise_power[channel][bin] =
                fmaxf(
                    denoise->noise_power[channel][bin] *
                    AUDIO_DENOISE_ADVANCED_MODEL_MARGIN,
                    AUDIO_DENOISE_ADVANCED_POWER_EPSILON);
            denoise->clean_power[channel][bin] =
                denoise->noise_power[channel][bin];
            denoise->gain_state[channel][bin] = 1.0f;
            denoise->target_gain[channel][bin] = 1.0f;
            denoise->speech_probability[channel][bin] = 0.0f;
        }
    }

    denoise->noise_model_ready = 1U;
    audio_voice_denoise_advanced_process_start(denoise);
    return 1U;
}

static void audio_voice_denoise_advanced_process_start(
    audio_voice_denoise_advanced_t *denoise)
{
    uint8_t channel;
    uint32_t bin;

    memset(denoise->previous_input,
           0,
           sizeof(denoise->previous_input));
    memset(denoise->overlap_output,
           0,
           sizeof(denoise->overlap_output));
    memset(denoise->speech_probability,
           0,
           sizeof(denoise->speech_probability));

    for (channel = 0U; channel < denoise->channels; channel++)
    {
        for (bin = 0U;
             bin < AUDIO_DENOISE_ADVANCED_BIN_COUNT;
             bin++)
        {
            denoise->gain_state[channel][bin] = 1.0f;
            denoise->target_gain[channel][bin] = 1.0f;
            denoise->clean_power[channel][bin] =
                denoise->noise_power[channel][bin];
        }
    }
}

void audio_voice_denoise_advanced_process(
    audio_voice_denoise_advanced_t *denoise,
    const int16_t *input,
    int16_t *output,
    uint32_t frame_count)
{
    uint8_t channel;

    if ((frame_count != AUDIO_DENOISE_ADVANCED_HOP_SIZE) ||
        (denoise->noise_model_ready == 0U))
    {
        memcpy(
            output,
            input,
            frame_count * denoise->channels * sizeof(int16_t));
        return;
    }

    for (channel = 0U; channel < denoise->channels; channel++)
    {
        audio_voice_denoise_advanced_make_spectrum(
            denoise,
            input,
            channel);
        audio_voice_denoise_advanced_process_spectrum(
            denoise,
            channel);
        audio_voice_denoise_advanced_synthesis(
            denoise,
            output,
            channel);
    }
}
