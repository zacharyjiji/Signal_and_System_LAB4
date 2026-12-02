/**
 ****************************************************************************************************
 * @file        main.c
 * @brief       实时监听、录音、离线处理和文件播放应用入口。
 *
 * @details
 * 程序持续运行完整音频通路，不使用 SD 卡、文件系统、WAV 解码器或屏幕。
 ****************************************************************************************************
 */

#include "./SYSTEM/sys/sys.h"
#include "./SYSTEM/delay/delay.h"
#include "./BSP/LED/led.h"
#include "./APP/audio_full_duplex.h"
#include "./APP/audio_control.h"
#include "./APP/audio_session.h"
#include "./APP/audio_status_indicator.h"

int main(void)
{
    uint32_t now_ms;
    uint32_t last_task_ms;
    uint16_t heartbeat_count = 0U;
    audio_control_event_t event;

    HAL_Init();                             /* 初始化 HAL 时基和底层平台。 */
    sys_stm32_clock_init(336, 8, 2, 7);     /* 将 STM32F407 系统时钟配置为 168 MHz。 */
    delay_init(168);                        /* 初始化毫秒和微秒延时功能。 */
    led_init();                             /* 初始化状态指示灯。 */

    now_ms = HAL_GetTick();
    last_task_ms = now_ms;
    audio_control_init(now_ms);             /* 初始化四按键和短按/长按识别。 */
    audio_full_duplex_init();               /* 启动 I2S 全双工 DMA。 */
    audio_session_init(now_ms);             /* 挂载 SD 卡并进入实时监听状态。 */

    while (1)
    {
        now_ms = HAL_GetTick();

        if ((uint32_t)(now_ms - last_task_ms) >= 10U)
        {
            last_task_ms = now_ms;
            event = audio_control_scan(now_ms);

            if (event != AUDIO_CONTROL_EVENT_NONE)
            {
                audio_session_handle_event(event, now_ms);
            }

            audio_session_task(now_ms);
            audio_status_indicator_task(now_ms);
            heartbeat_count++;

            if (heartbeat_count >= 50U)
            {
                heartbeat_count = 0U;
                LED0_TOGGLE();              /* DS0 每 500 ms 闪烁一次。 */
            }
        }

        __WFI();
    }
}
