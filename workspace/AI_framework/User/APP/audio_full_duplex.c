/**
 ****************************************************************************************************
 * @file        audio_full_duplex.c
 * @brief       麦克风到耳机的连续全双工音频传输。
 *
 * @details
 * 数据通路：
 *   ES8388 ADC -> I2S2ext 接收 DMA -> 软件队列 -> 自适应频谱降噪
 *   -> I2S2 发送 DMA -> ES8388 DAC -> 耳机。
 *
 * 当前测试版本关闭固定滤波和机器人变声，只启用自适应频谱降噪。
 ****************************************************************************************************
 */

#include "string.h"

#include "./APP/audio_full_duplex.h"
#include "./APP/audio_voice_denoise.h"
#include "./APP/audio_voice_filter.h"
#include "./APP/audio_voice_robot.h"
#include "./BSP/ES8388/es8388.h"
#include "./BSP/I2S/i2s.h"

/* 音频格式与参考录音机范例保持一致。 */
#define AUDIO_SAMPLE_RATE_HZ       44100U
#define AUDIO_BLOCK_BYTES          1024U
#define AUDIO_QUEUE_DEPTH          3U
#define AUDIO_CHANNEL_COUNT        2U

/* 默认关闭扬声器，因为麦克风直接送到扬声器时容易产生啸叫。 */
#define AUDIO_HEADPHONE_VOLUME     25U
#define AUDIO_SPEAKER_VOLUME       0U

/**
 * @brief  使用 32 位成员保证字对齐，同时通过 bytes 数组成员方便 DMA 按字节访问。
 */
typedef union
{
    uint32_t align_word;
    uint8_t bytes[AUDIO_BLOCK_BYTES];
} audio_block_t;

static audio_block_t s_rx_dma_buffer[2];
static audio_block_t s_tx_dma_buffer[2];
static audio_block_t s_audio_queue[AUDIO_QUEUE_DEPTH];

static volatile uint8_t s_queue_read_index;
static volatile uint8_t s_queue_write_index;
static audio_voice_denoise_t s_voice_denoise;
static audio_voice_filter_t s_voice_filter;
static audio_voice_robot_t s_robot_effect;

/**
 * @brief  将一个接收完成的数据块写入单生产者/单消费者队列。
 * @retval 0 表示成功，1 表示队列已满。
 */
static uint8_t audio_queue_write(const uint8_t *source)
{
    uint8_t next_write = (uint8_t)((s_queue_write_index + 1U) % AUDIO_QUEUE_DEPTH);

    if (next_write == s_queue_read_index)
    {
        return 1U;                              /* 消费者还没有释放队列槽位。 */
    }

    memcpy(s_audio_queue[s_queue_write_index].bytes, source, AUDIO_BLOCK_BYTES);
    s_queue_write_index = next_write;           /* 数据复制完成后才发布写位置。 */
    return 0U;
}

/**
 * @brief  从队列取出一个数据块，用于填充发送 DMA 缓冲区。
 * @retval 0 表示成功，1 表示当前没有可用的采集数据块。
 */
static uint8_t audio_queue_read(uint8_t *destination)
{
    if (s_queue_read_index == s_queue_write_index)
    {
        return 1U;
    }

    memcpy(destination, s_audio_queue[s_queue_read_index].bytes, AUDIO_BLOCK_BYTES);
    s_queue_read_index = (uint8_t)((s_queue_read_index + 1U) % AUDIO_QUEUE_DEPTH);
    return 0U;
}

/**
 * @brief  I2S 接收 DMA 传输完成回调。
 * @note   DMA 当前目标位用于判断刚刚完成的是哪一个缓冲区。
 */
static void audio_full_duplex_rx_callback(void)
{
    const uint8_t *completed_buffer;

    if ((I2SEXT_RX_DMASx->CR & (1UL << 19)) != 0U)
    {
        completed_buffer = s_rx_dma_buffer[0].bytes;
    }
    else
    {
        completed_buffer = s_rx_dma_buffer[1].bytes;
    }

    (void)audio_queue_write(completed_buffer);
}

/**
 * @brief  I2S 发送 DMA 传输完成回调。
 * @note   如果没有新的采集数据块，则填充静音，保证发送 DMA 持续运行。
 */
static void audio_full_duplex_tx_callback(void)
{
    uint8_t *completed_buffer;

    if ((I2S_TX_DMASx->CR & (1UL << 19)) != 0U)
    {
        completed_buffer = s_tx_dma_buffer[0].bytes;
    }
    else
    {
        completed_buffer = s_tx_dma_buffer[1].bytes;
    }

    if (audio_queue_read(completed_buffer) == 0U)
    {
        audio_voice_denoise_process(
            &s_voice_denoise,
            (const int16_t *)completed_buffer,
            (int16_t *)completed_buffer,
            AUDIO_BLOCK_BYTES / (sizeof(int16_t) * AUDIO_CHANNEL_COUNT));

        /*
         * 当前只测试频谱降噪，固定滤波暂时关闭。
        
        audio_voice_filter_process(
            &s_voice_filter,
            (const int16_t *)completed_buffer,
            (int16_t *)completed_buffer,
            AUDIO_BLOCK_BYTES / (sizeof(int16_t) * AUDIO_CHANNEL_COUNT));
        */

        /*
         *当前只测试频谱降噪，机器人变声暂时关闭。
        audio_voice_robot_process(
            &s_robot_effect,
            (const int16_t *)completed_buffer,
            (int16_t *)completed_buffer,
            AUDIO_BLOCK_BYTES / (sizeof(int16_t) * AUDIO_CHANNEL_COUNT),
            AUDIO_CHANNEL_COUNT);
        */
    }
    else
    {
        memset(completed_buffer, 0, AUDIO_BLOCK_BYTES);
    }
}

/**
 * @brief  配置 ES8388、I2S 收发 DMA，并启动采集和播放。
 */
void audio_full_duplex_init(void)
{
    memset(s_rx_dma_buffer, 0, sizeof(s_rx_dma_buffer));
    memset(s_tx_dma_buffer, 0, sizeof(s_tx_dma_buffer));
    memset(s_audio_queue, 0, sizeof(s_audio_queue));
    s_queue_read_index = 0U;
    s_queue_write_index = 0U;
    audio_voice_denoise_init(&s_voice_denoise, AUDIO_CHANNEL_COUNT);
    audio_voice_filter_init(
        &s_voice_filter,
        AUDIO_SAMPLE_RATE_HZ,
        AUDIO_CHANNEL_COUNT);
    audio_voice_robot_init(&s_robot_effect, AUDIO_SAMPLE_RATE_HZ);

    /*
     * ADC 将麦克风信号转换为 PCM，DAC 再将 PCM 转换为模拟音频输出。
     * 参考录音机范例只打开 ADC，全双工模式需要同时打开 ADC 和 DAC。
     */
    (void)es8388_init();
    es8388_adda_cfg(1, 1);                      /* 同时打开 DAC 和 ADC。 */
    es8388_input_cfg(0);                        /* 选择麦克风输入通道。 */
    es8388_mic_gain(6);                         /* 使用最大麦克风 PGA 增益。                        这个太高了会放大噪音，我调低了 8-->6 */
    es8388_alc_ctrl(0, 0, 0);                   /* 打开自动电平控制。                               这个我不懂但是我归零了(3, 4, 4) --> (0, 0, 0) */
    es8388_output_cfg(1, 1);                    /* 打开两个 DAC 输出通道。 */
    es8388_hpvol_set(AUDIO_HEADPHONE_VOLUME);
    es8388_spkvol_set(AUDIO_SPEAKER_VOLUME);
    es8388_i2s_cfg(0, 3);                       /* 使用 Philips I2S 格式和 16 位采样。 */

    /*
     * I2S2 作为时钟主机和发送端，I2S2ext 使用 I2S2 产生的时钟接收 ADC 数据。
     * 这样采集和播放共享同一个采样时钟。
     */
    i2s_init(I2S_STANDARD_PHILIPS,
             I2S_MODE_MASTER_TX,
             I2S_CPOL_LOW,
             I2S_DATAFORMAT_16B);
    i2sext_init(I2S_STANDARD_PHILIPS,
                I2S_MODE_SLAVE_RX,
                I2S_CPOL_LOW,
                I2S_DATAFORMAT_16B);
    (void)i2s_samplerate_set(AUDIO_SAMPLE_RATE_HZ);

    /*
     * I2S 驱动的 DMA 数量参数以半字为单位，而每个队列块按字节定义，
     * 因此收发两个方向都使用 AUDIO_BLOCK_BYTES / 2。
     */
    i2s_tx_dma_init(s_tx_dma_buffer[0].bytes,
                    s_tx_dma_buffer[1].bytes,
                    AUDIO_BLOCK_BYTES / 2U);
    i2sext_rx_dma_init(s_rx_dma_buffer[0].bytes,
                       s_rx_dma_buffer[1].bytes,
                       AUDIO_BLOCK_BYTES / 2U);

    i2s_tx_callback = audio_full_duplex_tx_callback;
    i2s_rx_callback = audio_full_duplex_rx_callback;

    i2s_play_start();                           /* 使用初始静音块启动发送 DMA。 */
    i2s_rec_start();                            /* 在共享时钟下启动麦克风采集。 */
}
