/**
 ****************************************************************************************************
 * @file        audio_voice_robot.h
 * @brief       机器人变声效果的纯 C 接口。
 *
 * @details
 * 本模块只处理交错的 16 位 PCM 数据，不依赖 ES8388、I2S、DMA、屏幕或文件系统。
 ****************************************************************************************************
 */

#ifndef __AUDIO_VOICE_ROBOT_H
#define __AUDIO_VOICE_ROBOT_H

#include <stdint.h>

/**
 * @brief  机器人效果运行状态。
 */
typedef struct
{
    uint32_t phase;             /* 正弦调制波相位，整个 uint32_t 范围对应一个周期。 */
    uint32_t phase_increment;   /* 每个采样点增加的正弦调制波相位。 */
} audio_voice_robot_t;

/**
 * @brief  初始化机器人效果。
 * @param  effect      : 效果状态指针。
 * @param  sample_rate : 输入 PCM 的采样率，必须大于 0。
 */
void audio_voice_robot_init(audio_voice_robot_t *effect, uint32_t sample_rate);

/**
 * @brief  对一块交错 PCM 数据应用机器人效果。
 * @param  effect      : 已初始化的效果状态。
 * @param  input       : 输入 PCM，每个采样为 int16_t。
 * @param  output      : 输出 PCM，长度必须与输入相同，可以与 input 相同。
 * @param  frame_count : 每个声道的采样点数。
 * @param  channels    : 声道数，立体声数据按 L、R、L、R 排列。
 */
void audio_voice_robot_process(audio_voice_robot_t *effect,
                               const int16_t *input,
                               int16_t *output,
                               uint32_t frame_count,
                               uint8_t channels);

#endif
