/**
 ****************************************************************************************************
 * @file        main.c
 * @brief       麦克风采集和耳机播放的全双工示例。
 *
 * @details
 * 程序持续运行完整音频通路，不使用 SD 卡、文件系统、WAV 解码器或变声算法。
 ****************************************************************************************************
 */

#include "./SYSTEM/sys/sys.h"
#include "./SYSTEM/delay/delay.h"
#include "./BSP/LED/led.h"
#include "./BSP/LCD/lcd.h"
#include "./APP/audio_full_duplex.h"

int main(void)
{
    HAL_Init();                             /* 初始化 HAL 时基和底层平台。 */
    sys_stm32_clock_init(336, 8, 2, 7);     /* 将 STM32F407 系统时钟配置为 168 MHz。 */
    delay_init(168);                        /* 初始化毫秒和微秒延时功能。 */
    led_init();                             /* 初始化状态指示灯。 */
    lcd_init();                             /* 初始化 MCU 屏。 */

    audio_full_duplex_init();               /* 启动麦克风采集和耳机播放。 */

    lcd_show_string(30, 30, 300, 16, 16, "FULL-DUPLEX AUDIO", RED);
    lcd_show_string(30, 50, 300, 16, 16, "MIC -> ES8388 -> HP", RED);
    lcd_show_string(30, 70, 300, 16, 16, "44.1 kHz / 16-bit", RED);
    lcd_show_string(30, 90, 300, 16, 16, "Use headphones", RED);

    while (1)
    {
        LED0_TOGGLE();                      /* 翻转 DS0，用于指示程序正在运行。 */
        delay_ms(500);
    }
}
