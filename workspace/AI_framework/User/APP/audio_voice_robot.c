/**
 ****************************************************************************************************
 * @file        audio_voice_robot.c
 * @brief       基于环形调制的机器人变声效果。
 *
 * @details
 * 机器人效果将原始声音与低频正弦调制后的声音混合：
 *   wet = input * modulation
 *   output = dry * (1 - mix) + wet * mix
 *
 * 这里使用 64 点 Q15 正弦表和整数运算，避免逐采样调用浮点三角函数。
 * dry：未处理原声；wet：经过效果处理的声音；Q15：[-1, 1) 的 16 位定点数。
 * 注意：该算法仅保留用于对照，当前活动管线已改用小黄人变声。
 ****************************************************************************************************
 */

#include "./APP/audio_voice_robot.h"

#define ROBOT_MODULATION_HZ     30U
#define ROBOT_TABLE_SIZE        64U
#define ROBOT_TABLE_SHIFT       26U
#define ROBOT_MIX_Q15           19661     /* 19661 / 32768，约等于 0.60。 */
#define ROBOT_FULL_SCALE_Q15    32767

/* 64 点正弦表，数值范围约为 -32767 到 32767。 */
static const int16_t s_robot_sine_q15[ROBOT_TABLE_SIZE] =
{
        0,   3212,   6393,   9512,  12539,  15446,  18204,  20787,
    23170,  25329,  27245,  28898,  30273,  31356,  32137,  32609,
    32767,  32609,  32137,  31356,  30273,  28898,  27245,  25329,
    23170,  20787,  18204,  15446,  12539,   9512,   6393,   3212,
        0,  -3212,  -6393,  -9512, -12539, -15446, -18204, -20787,
   -23170, -25329, -27245, -28898, -30273, -31356, -32137, -32609,
   -32767, -32609, -32137, -31356, -30273, -28898, -27245, -25329,
   -23170, -20787, -18204, -15446, -12539,  -9512,  -6393,  -3212
};

/**
 * @brief  初始化机器人效果并计算 30 Hz 调制波的相位步长。
 * @param  effect      : 效果状态指针。
 * @param  sample_rate : 输入 PCM 的采样率，必须大于 0。
 */
void audio_voice_robot_init(audio_voice_robot_t *effect, uint32_t sample_rate)
{
    /* 把调制频率换算为每个采样点增加的 32 位相位步长。 */
    effect->phase = 0U;
    effect->phase_increment =
        (uint32_t)(((uint64_t)ROBOT_MODULATION_HZ << 32U) / sample_rate);
}

/**
 * @brief  对一块交错 PCM 数据应用机器人效果。
 * @param  effect      : 已初始化的效果状态。
 * @param  input       : 输入 PCM，每个采样为 int16_t。
 * @param  output      : 输出 PCM，可以与 input 相同。
 * @param  frame_count : 每个声道的采样点数。
 * @param  channels    : 声道数。
 */
void audio_voice_robot_process(audio_voice_robot_t *effect,
                               const int16_t *input,
                               int16_t *output,
                               uint32_t frame_count,
                               uint8_t channels)
{
    uint32_t frame;
    uint8_t channel;

    /* 逐采样计算低频调制值，再与原声按比例混合。 */
    for (frame = 0U; frame < frame_count; frame++)
    {
        uint32_t table_index = effect->phase >> ROBOT_TABLE_SHIFT;
        int32_t modulation = s_robot_sine_q15[table_index];

        for (channel = 0U; channel < channels; channel++)
        {
            uint32_t index = frame * channels + channel;
            int32_t dry_sample = input[index];
            int32_t wet_sample = (dry_sample * modulation) >> 15;
            int32_t mixed_sample =
                (dry_sample * (ROBOT_FULL_SCALE_Q15 - ROBOT_MIX_Q15)
                 + wet_sample * ROBOT_MIX_Q15) >> 15;

            output[index] = (int16_t)mixed_sample;
        }

        effect->phase += effect->phase_increment;
    }
}
