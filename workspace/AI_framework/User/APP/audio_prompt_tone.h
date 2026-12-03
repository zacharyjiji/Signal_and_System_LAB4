/**
 ****************************************************************************************************
 * @file        audio_prompt_tone.h
 * @brief       耳机操作提示音的纯 C 接口。
 *
 * @details
 * 提示音只在 TX 输出路径混音，不进入麦克风原始录音或离线处理文件。
 ****************************************************************************************************
 */

#ifndef __AUDIO_PROMPT_TONE_H
#define __AUDIO_PROMPT_TONE_H

#include <stdint.h>

typedef struct
{
    uint32_t phase;              /* 32 位环形相位，高 6 位选择正弦表。 */
    uint32_t phase_increment;    /* 每个采样点增加的相位。 */
    uint32_t remaining_frames;   /* 剩余输出帧数。 */
    uint32_t duration_frames;    /* 提示音总持续帧数。 */
    volatile uint8_t pending;    /* 主循环请求，TX 中断消费。 */
} audio_prompt_tone_t;

/** @brief 初始化提示音频率、相位和持续时间。 */
void audio_prompt_tone_init(audio_prompt_tone_t *tone, uint32_t sample_rate);

/** @brief 请求一次提示音；在下一个 TX 音频块边界开始播放。 */
void audio_prompt_tone_request(audio_prompt_tone_t *tone);

/** @brief 将正在播放的提示音混入一个 TX PCM 块。 */
void audio_prompt_tone_process(audio_prompt_tone_t *tone,
                               int16_t *block,
                               uint32_t frame_count,
                               uint8_t channels);

#endif
