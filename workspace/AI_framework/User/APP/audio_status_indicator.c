/**
 ****************************************************************************************************
 * @file        audio_status_indicator.c
 * @brief       DS1 录音状态指示灯控制。
 *
 * @details
 * 熄灭：空闲；常亮：录音；快速闪烁：离线处理；
 * 三秒周期慢速闪烁：文件或 SD 卡错误。
 *
 * DS1 只显示状态，不表示音频数据本身有效。所有计时均使用递增的毫秒 tick。
 ****************************************************************************************************
 */

#include "./APP/audio_status_indicator.h"
#include "./BSP/LED/led.h"

#define AUDIO_STATUS_PROCESS_TOGGLE_MS   120U
#define AUDIO_STATUS_ERROR_TOGGLE_MS     1500U

static audio_status_t s_status;
static uint32_t s_last_toggle_tick;

void audio_status_indicator_init(uint32_t now_ms)
{
    /* 默认进入空闲状态，因此 DS1 熄灭。 */
    s_status = AUDIO_STATUS_IDLE;
    s_last_toggle_tick = now_ms;
    LED1(1);
}

void audio_status_indicator_set(audio_status_t status, uint32_t now_ms)
{
    /* 状态变化时重新开始计时，避免继承上一状态的闪烁相位。 */
    s_status = status;
    s_last_toggle_tick = now_ms;

    if (status == AUDIO_STATUS_RECORDING)
    {
        LED1(0);
    }
    else if (status == AUDIO_STATUS_IDLE)
    {
        LED1(1);
    }
}

void audio_status_indicator_task(uint32_t now_ms)
{
    uint32_t interval;

    if (s_status == AUDIO_STATUS_RECORDING)
    {
        LED1(0);
        return;
    }

    if (s_status == AUDIO_STATUS_IDLE)
    {
        LED1(1);
        return;
    }

    interval = (s_status == AUDIO_STATUS_PROCESSING)
             ? AUDIO_STATUS_PROCESS_TOGGLE_MS
             : AUDIO_STATUS_ERROR_TOGGLE_MS;

    /* 只有达到当前状态的翻转周期才改变 LED，主循环无需阻塞等待。 */
    if ((uint32_t)(now_ms - s_last_toggle_tick) >= interval)
    {
        s_last_toggle_tick = now_ms;
        LED1_TOGGLE();
    }
}
