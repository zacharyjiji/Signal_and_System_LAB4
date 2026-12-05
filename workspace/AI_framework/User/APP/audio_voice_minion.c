/**
 ****************************************************************************************************
 * @file        audio_voice_minion.c
 * @brief       使用双读头变调和三级滤波生成卡通小黄人音色。
 *
 * @details
 * 每个声道使用环形 PCM 缓冲和两个相差半个颗粒的读取头。两个读取头以 4/3 的速率读取历史
 * 采样，并通过互补 Hann 窗交叉淡化，从而在保持输出时长不变的前提下把音调提高约 5 个半音。
 *
 * 变调后再执行三级轻量滤波：
 *   180 Hz 高通 -> 2.5 kHz 峰值提升 -> 8 kHz 低通。
 *
 * 所有状态均为固定大小，不在音频处理路径中申请动态内存。
 *
 * PCM：Pulse Code Modulation，脉冲编码调制。
 * Q15：把约 [-1, 1) 映射到 16 位整数的定点格式。
 * Q16：低 16 位保存小数部分，用于连续读取环形缓冲。
 * HPF：High-Pass Filter，高通滤波器。
 * LPF：Low-Pass Filter，低通滤波器。
 ****************************************************************************************************
 */

#include <math.h>
#include <string.h>

#include "./APP/audio_voice_minion.h"

#define AUDIO_MINION_RING_FRAMES             2048U
#define AUDIO_MINION_GRAIN_FRAMES             768U
#define AUDIO_MINION_HALF_GRAIN_FRAMES        384U
#define AUDIO_MINION_BASE_DELAY_FRAMES         768U
/* 在基准延迟之前最多再搜索 512 帧，每隔 4 帧比较一个候选位置。 */
#define AUDIO_MINION_SEARCH_FRAMES            512U
#define AUDIO_MINION_SEARCH_STRIDE              4U
#define AUDIO_MINION_MATCH_SAMPLES             16U
#define AUDIO_MINION_MATCH_STRIDE               4U
#define AUDIO_MINION_RING_MASK                (AUDIO_MINION_RING_FRAMES - 1U)
#define AUDIO_MINION_INITIAL_DELAY_B_FRAMES   640U

#define AUDIO_MINION_RING_Q16 \
    ((uint32_t)AUDIO_MINION_RING_FRAMES << 16U)
#define AUDIO_MINION_BASE_DELAY_Q16 \
    ((uint32_t)AUDIO_MINION_BASE_DELAY_FRAMES << 16U)
#define AUDIO_MINION_INITIAL_DELAY_B_Q16 \
    ((uint32_t)AUDIO_MINION_INITIAL_DELAY_B_FRAMES << 16U)

/*
 * Q16 读取步长 4/3 => 1.333，对应约 +4.98 半音。
 * 87381 是 4/3 × 65536 的整数近似值。
 */
#define AUDIO_MINION_PITCH_STEP_Q16           87381U

#define AUDIO_MINION_PI                      3.14159265358979323846f
#define AUDIO_MINION_FULL_SCALE              32768.0f

#define AUDIO_MINION_HIGHPASS_HZ               180.0f
#define AUDIO_MINION_PEAK_HZ                  2500.0f
#define AUDIO_MINION_LOWPASS_HZ               8000.0f
#define AUDIO_MINION_EDGE_Q                     0.70710678f
#define AUDIO_MINION_PEAK_Q                     1.20f
#define AUDIO_MINION_PEAK_GAIN_DB               4.0f

/**
 * @brief  清零单个二阶滤波器的延迟状态。
 */
static void audio_minion_biquad_reset(audio_voice_minion_biquad_t *section)
{
    section->z1 = 0.0f;
    section->z2 = 0.0f;
}

/**
 * @brief  按 RBJ 公式设计二阶高通滤波器。
 */
static void audio_minion_biquad_highpass(audio_voice_minion_biquad_t *section,
                                         float sample_rate,
                                         float cutoff_hz,
                                         float q)
{
    /* RBJ Audio EQ Cookbook 公式：用截止频率和品质因数 Q 计算二阶 IIR 系数。 */
    float omega = 2.0f * AUDIO_MINION_PI * cutoff_hz / sample_rate;
    float cosine = cosf(omega);
    float alpha = sinf(omega) / (2.0f * q);
    float a0 = 1.0f + alpha;

    section->b0 = (1.0f + cosine) * 0.5f / a0;
    section->b1 = -(1.0f + cosine) / a0;
    section->b2 = section->b0;
    section->a1 = -2.0f * cosine / a0;
    section->a2 = (1.0f - alpha) / a0;
    audio_minion_biquad_reset(section);
}

/**
 * @brief  按 RBJ 公式设计二阶峰值提升滤波器。
 */
static void audio_minion_biquad_peak(audio_voice_minion_biquad_t *section,
                                     float sample_rate,
                                     float center_hz,
                                     float q,
                                     float gain_db)
{
    /* 峰值提升增加中高频共鸣，形成更明显的卡通“鼻音”感。 */
    float amplitude = powf(10.0f, gain_db / 40.0f);
    float omega = 2.0f * AUDIO_MINION_PI * center_hz / sample_rate;
    float cosine = cosf(omega);
    float alpha = sinf(omega) / (2.0f * q);
    float a0 = 1.0f + alpha / amplitude;

    section->b0 = (1.0f + alpha * amplitude) / a0;
    section->b1 = -2.0f * cosine / a0;
    section->b2 = (1.0f - alpha * amplitude) / a0;
    section->a1 = -2.0f * cosine / a0;
    section->a2 = (1.0f - alpha / amplitude) / a0;
    audio_minion_biquad_reset(section);
}

/**
 * @brief  按 RBJ 公式设计二阶低通滤波器。
 */
static void audio_minion_biquad_lowpass(audio_voice_minion_biquad_t *section,
                                        float sample_rate,
                                        float cutoff_hz,
                                        float q)
{
    /* 低通限制变调插值可能产生的高频颗粒和刺耳成分。 */
    float omega = 2.0f * AUDIO_MINION_PI * cutoff_hz / sample_rate;
    float cosine = cosf(omega);
    float alpha = sinf(omega) / (2.0f * q);
    float one_minus_cosine = 1.0f - cosine;
    float a0 = 1.0f + alpha;

    section->b0 = one_minus_cosine * 0.5f / a0;
    section->b1 = one_minus_cosine / a0;
    section->b2 = section->b0;
    section->a1 = -2.0f * cosine / a0;
    section->a2 = (1.0f - alpha) / a0;
    audio_minion_biquad_reset(section);
}

/**
 * @brief  执行一个转置直接 II 型二阶滤波器。
 */
static float audio_minion_biquad_process(audio_voice_minion_biquad_t *section,
                                         float input)
{
    /* 转置直接 II 型结构，仅保存两个历史状态，适合逐采样实时处理。 */
    float output = section->b0 * input + section->z1;

    section->z1 = section->b1 * input - section->a1 * output + section->z2;
    section->z2 = section->b2 * input - section->a2 * output;
    return output;
}

/**
 * @brief  生成两个相差半周期的互补 Hann 窗，用于读取头交叉淡化。
 */
static void audio_minion_make_envelope(int16_t *envelope)
{
    /* 预先生成 Hann 窗表，运行时不调用耗时的 cosf()。 */
    uint32_t sample;

    for (sample = 0U; sample < AUDIO_MINION_GRAIN_FRAMES; sample++)
    {
        float phase =
            2.0f * AUDIO_MINION_PI * (float)sample
            / (float)AUDIO_MINION_GRAIN_FRAMES;
        float value = (0.5f - 0.5f * cosf(phase)) * 32767.0f;

        envelope[sample] = (int16_t)(value + 0.5f);
    }
}

/**
 * @brief  计算当前写位置之前指定延迟量对应的环形缓冲位置。
 */
static uint32_t audio_minion_delay_position(uint32_t write_index,
                                            uint32_t delay_q16)
{
    /* 从当前写位置向后回退指定 Q16 延迟，并处理环形回绕。 */
    uint32_t write_q16 = write_index << 16U;

    if (write_q16 >= delay_q16)
    {
        return write_q16 - delay_q16;
    }

    return AUDIO_MINION_RING_Q16 - (delay_q16 - write_q16);
}

/**
 * @brief  对齐新旧读取头附近的波形，减轻固定拼接点产生的杂音。
 */
static uint32_t audio_minion_match_position(const audio_voice_minion_t *effect,
                                            uint32_t active_q16)
{
    uint32_t base = audio_minion_delay_position(effect->write_index,
                                                AUDIO_MINION_BASE_DELAY_Q16) >> 16U;
    uint32_t active = active_q16 >> 16U;
    uint32_t best = base;
    uint32_t best_error = UINT32_MAX;
    uint32_t offset;

    /* 两个声道共用拼接位置。误差已超过当前最优值时提前结束比较。 */
    for (offset = 0U; offset <= AUDIO_MINION_SEARCH_FRAMES;
         offset += AUDIO_MINION_SEARCH_STRIDE)
    {
        uint32_t candidate = (base - offset) & AUDIO_MINION_RING_MASK;
        uint32_t error = 0U;
        uint32_t tap;

        for (tap = 0U; tap < AUDIO_MINION_MATCH_SAMPLES; tap++)
        {
            uint32_t distance = tap * AUDIO_MINION_MATCH_STRIDE;
            uint32_t a = (active + distance) & AUDIO_MINION_RING_MASK;
            uint32_t b = (candidate + distance) & AUDIO_MINION_RING_MASK;
            uint8_t channel;

            for (channel = 0U; channel < effect->channels; channel++)
            {
                int32_t diff = (int32_t)effect->ring[channel][a]
                             - (int32_t)effect->ring[channel][b];
                error += (uint32_t)((diff < 0) ? -diff : diff);
            }
            if (error >= best_error)
            {
                break;
            }
        }
        if (error < best_error)
        {
            best_error = error;
            best = candidate;
            if (error == 0U)
            {
                break;
            }
        }
    }

    /* 保留旧读取头的小数相位，使两段的插值位置一致。 */
    return (best << 16U) | (active_q16 & 0xFFFFU);
}

/**
 * @brief  在环形缓冲中按 16.16 位置读取一个线性插值采样。
 */
static int16_t audio_minion_read_interpolated(const int16_t *ring,
                                              uint32_t position_q16)
{
    /* 读取头通常位于两个整数采样之间，使用线性插值估计连续值。 */
    uint32_t index = position_q16 >> 16U;
    uint32_t fraction = position_q16 & 0xFFFFU;
    uint32_t next_index =
        (index + 1U < AUDIO_MINION_RING_FRAMES) ? index + 1U : 0U;
    int32_t difference = (int32_t)ring[next_index] - (int32_t)ring[index];
    int32_t correction =
        (difference * (int32_t)(fraction >> 8U)) >> 8U;

    return (int16_t)((int32_t)ring[index] + correction);
}

/**
 * @brief  将滤波结果四舍五入并限制到 16 位有符号 PCM 范围。
 */
static int16_t audio_minion_float_to_pcm(float sample)
{
    /* 将滤波结果四舍五入并限制到 16 位有符号 PCM 范围。 */
    sample += (sample >= 0.0f) ? 0.5f : -0.5f;

    if (sample > 32767.0f)
    {
        sample = 32767.0f;
    }
    else if (sample < -32768.0f)
    {
        sample = -32768.0f;
    }

    return (int16_t)sample;
}

void audio_voice_minion_init(audio_voice_minion_t *effect,
                             uint32_t sample_rate,
                             uint8_t channels)
{
    uint8_t channel;
    float sample_rate_hz = (float)sample_rate;

    effect->channels =
        (channels > AUDIO_VOICE_MINION_MAX_CHANNELS)
        ? AUDIO_VOICE_MINION_MAX_CHANNELS : channels;
    effect->pitch_step_q16 = AUDIO_MINION_PITCH_STEP_Q16;
    /* 三角函数和滤波系数只在初始化时计算，实时路径只执行查表和乘加。 */
    audio_minion_make_envelope(effect->envelope);

    for (channel = 0U; channel < effect->channels; channel++)
    {
        audio_minion_biquad_highpass(
            &effect->filters[channel][0],
            sample_rate_hz,
            AUDIO_MINION_HIGHPASS_HZ,
            AUDIO_MINION_EDGE_Q);
        audio_minion_biquad_peak(
            &effect->filters[channel][1],
            sample_rate_hz,
            AUDIO_MINION_PEAK_HZ,
            AUDIO_MINION_PEAK_Q,
            AUDIO_MINION_PEAK_GAIN_DB);
        audio_minion_biquad_lowpass(
            &effect->filters[channel][2],
            sample_rate_hz,
            AUDIO_MINION_LOWPASS_HZ,
            AUDIO_MINION_EDGE_Q);
    }

    audio_voice_minion_reset(effect);
}

void audio_voice_minion_reset(audio_voice_minion_t *effect)
{
    uint8_t channel;
    uint8_t stage;

    /* 清空历史 PCM，防止重新启用效果时读到上一次运行留下的数据。 */
    memset(effect->ring, 0, sizeof(effect->ring));
    effect->write_index = 0U;
    effect->grain_phase = 0U;
    effect->read_a_q16 =
        AUDIO_MINION_RING_Q16 - AUDIO_MINION_BASE_DELAY_Q16;
    effect->read_b_q16 =
        AUDIO_MINION_RING_Q16 - AUDIO_MINION_INITIAL_DELAY_B_Q16;

    for (channel = 0U; channel < effect->channels; channel++)
    {
        for (stage = 0U;
             stage < AUDIO_VOICE_MINION_FILTER_STAGE_COUNT;
             stage++)
        {
            audio_minion_biquad_reset(&effect->filters[channel][stage]);
        }
    }
}

void audio_voice_minion_process(audio_voice_minion_t *effect,
                                const int16_t *input,
                                int16_t *output,
                                uint32_t frame_count,
                                uint8_t channels)
{
    uint32_t frame;
    uint8_t channel;

    if ((effect->channels == 0U) || (effect->channels != channels))
    {
        return;
    }

    /* 逐帧处理：写入当前历史，再从两个读取头合成变调结果。 */
    for (frame = 0U; frame < frame_count; frame++)
    {
        uint16_t envelope_a;
        uint16_t envelope_b;
        uint32_t envelope_index_b;

        for (channel = 0U; channel < channels; channel++)
        {
            uint32_t input_index = frame * channels + channel;
            effect->ring[channel][effect->write_index] = input[input_index];
        }

        effect->write_index++;
        if (effect->write_index >= AUDIO_MINION_RING_FRAMES)
        {
            effect->write_index = 0U;
        }

        /*
         * 读取头在自己的窗口边界静默重置。两个窗口相差半周期，
         * 因而一个读取头跳回时，另一个仍以接近满幅输出。
         */
        /*
         * 读取头在自己的窗口边界静默重置。两个重置点相差半周期，
         * 因而一个读取头跳回时，另一个仍在输出，不会产生空白。
         */
        if (effect->grain_phase == 0U)
        {
            effect->read_a_q16 = audio_minion_match_position(
                effect, effect->read_b_q16);
        }
        else if (effect->grain_phase == AUDIO_MINION_HALF_GRAIN_FRAMES)
        {
            effect->read_b_q16 = audio_minion_match_position(
                effect, effect->read_a_q16);
        }

        envelope_a = (uint16_t)effect->envelope[effect->grain_phase];
        envelope_index_b =
            (effect->grain_phase + AUDIO_MINION_HALF_GRAIN_FRAMES)
            % AUDIO_MINION_GRAIN_FRAMES;
        envelope_b = (uint16_t)effect->envelope[envelope_index_b];

        /* 两个读取头按互补 Hann 包络混合，再执行三级滤波。 */
        for (channel = 0U; channel < channels; channel++)
        {
            uint32_t output_index = frame * channels + channel;
            int32_t sample_a = audio_minion_read_interpolated(
                effect->ring[channel],
                effect->read_a_q16);
            int32_t sample_b = audio_minion_read_interpolated(
                effect->ring[channel],
                effect->read_b_q16);
            int32_t shifted = (sample_a * (int32_t)envelope_a
                               + sample_b * (int32_t)envelope_b) >> 15U;
            float filtered = (float)shifted / AUDIO_MINION_FULL_SCALE;
            uint8_t stage;

            for (stage = 0U;
                 stage < AUDIO_VOICE_MINION_FILTER_STAGE_COUNT;
                 stage++)
            {
                filtered = audio_minion_biquad_process(
                    &effect->filters[channel][stage],
                    filtered);
            }

            output[output_index] =
                audio_minion_float_to_pcm(filtered * AUDIO_MINION_FULL_SCALE);
        }

        effect->read_a_q16 += effect->pitch_step_q16;
        if (effect->read_a_q16 >= AUDIO_MINION_RING_Q16)
        {
            effect->read_a_q16 -= AUDIO_MINION_RING_Q16;
        }

        effect->read_b_q16 += effect->pitch_step_q16;
        if (effect->read_b_q16 >= AUDIO_MINION_RING_Q16)
        {
            effect->read_b_q16 -= AUDIO_MINION_RING_Q16;
        }

        effect->grain_phase++;
        if (effect->grain_phase >= AUDIO_MINION_GRAIN_FRAMES)
        {
            effect->grain_phase = 0U;
        }
    }
}
