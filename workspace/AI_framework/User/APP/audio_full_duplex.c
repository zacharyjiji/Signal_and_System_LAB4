/**
 ****************************************************************************************************
 * @file        audio_full_duplex.c
 * @brief       麦克风到耳机的连续全双工音频传输。
 *
 * @details
 * 数据通路：
 *   ES8388 ADC -> I2S2ext 接收 DMA -> 实时软件队列 -> DSP 管线
 *   -> I2S2 发送 DMA -> ES8388 DAC -> 耳机。
 *
 * 播放 SD 文件时，发送 DMA 改从文件播放队列取数据，并关闭实时监听。
 ****************************************************************************************************
 */

#include "string.h"

#include "./APP/audio_full_duplex.h"
#include "./APP/audio_pipeline.h"
#include "./APP/audio_prompt_tone.h"
#include "./BSP/ES8388/es8388.h"
#include "./BSP/I2S/i2s.h"

/* 音频格式与参考录音机范例保持一致。 */
#define AUDIO_SAMPLE_RATE_HZ       44100U
#define AUDIO_BLOCK_BYTES          1024U

/*
 * 一次 RX DMA 完成交付 4 个普通实时音频块；录音侧使用一个 4096 字节 FIFO
 * 元素，结构参考录音机例程。队列均保留一个空槽区分满和空。
 */
#define AUDIO_QUEUE_DEPTH          8U
#define AUDIO_RX_DMA_BLOCK_COUNT   4U
#define AUDIO_RX_DMA_BUFFER_BYTES \
    (AUDIO_BLOCK_BYTES * AUDIO_RX_DMA_BLOCK_COUNT)
#define AUDIO_CAPTURE_QUEUE_DEPTH  6U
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

/**
 * @brief  RX DMA 使用更大的硬件缓冲，覆盖 SD 阻塞写卡期间无法执行中断的时间。
 */
typedef union
{
    uint32_t align_word;
    uint8_t bytes[AUDIO_RX_DMA_BUFFER_BYTES];
} audio_rx_dma_buffer_t;

/**
 * @brief  录音 FIFO 使用 4096 字节块，降低主循环调用 FATFS 的频率。
 */
typedef union
{
    uint32_t align_word;
    uint8_t bytes[AUDIO_CAPTURE_BLOCK_BYTES];
} audio_capture_block_t;

static audio_rx_dma_buffer_t s_rx_dma_buffer[2];
static audio_block_t s_tx_dma_buffer[2];
static audio_block_t s_audio_queue[AUDIO_QUEUE_DEPTH];
static audio_capture_block_t s_capture_queue[AUDIO_CAPTURE_QUEUE_DEPTH];
static audio_block_t s_playback_queue[AUDIO_PLAYBACK_QUEUE_DEPTH];

static volatile uint8_t s_queue_read_index;
static volatile uint8_t s_queue_write_index;
static volatile uint8_t s_capture_read_index;
static volatile uint8_t s_capture_write_index;
static volatile uint8_t s_playback_read_index;
static volatile uint8_t s_playback_write_index;
static volatile uint8_t s_capture_enabled;
static volatile uint8_t s_playback_enabled;
static volatile uint8_t s_requested_denoise;
static volatile uint8_t s_requested_voice_effect;
static audio_pipeline_t s_pipeline;
static audio_prompt_tone_t s_prompt_tone;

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
 * @brief  从实时接收 DMA 回调写入录音队列。
 */
static void audio_capture_queue_write(const uint8_t *source)
{
    uint8_t next_write =
        (uint8_t)((s_capture_write_index + 1U) % AUDIO_CAPTURE_QUEUE_DEPTH);

    if (next_write == s_capture_read_index)
    {
        return;
    }

    memcpy(s_capture_queue[s_capture_write_index].bytes,
           source,
           AUDIO_CAPTURE_BLOCK_BYTES);
    s_capture_write_index = next_write;
}

/**
 * @brief  从文件播放队列取出一个音频块。
 * @retval 0 表示成功，1 表示队列为空。
 */
static uint8_t audio_playback_queue_read(uint8_t *destination)
{
    if (s_playback_read_index == s_playback_write_index)
    {
        return 1U;
    }

    memcpy(destination,
           s_playback_queue[s_playback_read_index].bytes,
           AUDIO_BLOCK_BYTES);
    s_playback_read_index =
        (uint8_t)((s_playback_read_index + 1U) % AUDIO_PLAYBACK_QUEUE_DEPTH);
    return 0U;
}

/**
 * @brief  I2S 接收 DMA 传输完成回调。
 * @note   DMA 当前目标位用于判断刚刚完成的是哪一个缓冲区。
 */
static void audio_full_duplex_rx_callback(void)
{
    const uint8_t *completed_buffer;
    uint32_t block_index;

    if ((I2SEXT_RX_DMASx->CR & (1UL << 19)) != 0U)
    {
        completed_buffer = s_rx_dma_buffer[0].bytes;
    }
    else
    {
        completed_buffer = s_rx_dma_buffer[1].bytes;
    }

    /*
     * SDIO 阻塞轮询期间会关闭中断。一次 DMA 完成可能已经包含多个普通音频块，
     * 因此在这里按固定块拆分，避免大的 DMA 缓冲改变录音 WAV 的块格式。
     */
    for (block_index = 0U;
         block_index < AUDIO_RX_DMA_BLOCK_COUNT;
         block_index++)
    {
        const uint8_t *block =
            completed_buffer + block_index * AUDIO_BLOCK_BYTES;

        (void)audio_queue_write(block);
    }

    if (s_capture_enabled)
    {
        audio_capture_queue_write(completed_buffer);
    }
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

    if (s_playback_enabled)
    {
        if (audio_playback_queue_read(completed_buffer) != 0U)
        {
            memset(completed_buffer, 0, AUDIO_BLOCK_BYTES);
        }
    }
    else
    {
        if (s_pipeline.denoise_enabled != s_requested_denoise)
        {
            audio_pipeline_set_denoise(&s_pipeline, s_requested_denoise);
        }

        if (s_pipeline.voice_effect_enabled != s_requested_voice_effect)
        {
            audio_pipeline_set_voice_effect(
                &s_pipeline,
                s_requested_voice_effect);
        }

        if (audio_queue_read(completed_buffer) == 0U)
        {
            audio_pipeline_process(
                &s_pipeline,
                (const int16_t *)completed_buffer,
                (int16_t *)completed_buffer,
                AUDIO_BLOCK_BYTES / (sizeof(int16_t) * AUDIO_CHANNEL_COUNT),
                AUDIO_CHANNEL_COUNT);
        }
        else
        {
            memset(completed_buffer, 0, AUDIO_BLOCK_BYTES);
        }
    }

    audio_prompt_tone_process(
        &s_prompt_tone,
        (int16_t *)completed_buffer,
        AUDIO_BLOCK_BYTES / (sizeof(int16_t) * AUDIO_CHANNEL_COUNT),
        AUDIO_CHANNEL_COUNT);
}

/**
 * @brief  配置 ES8388、I2S 收发 DMA，并启动采集和播放。
 */
void audio_full_duplex_init(void)
{
    memset(s_rx_dma_buffer, 0, sizeof(s_rx_dma_buffer));
    memset(s_tx_dma_buffer, 0, sizeof(s_tx_dma_buffer));
    memset(s_audio_queue, 0, sizeof(s_audio_queue));
    memset(s_capture_queue, 0, sizeof(s_capture_queue));
    memset(s_playback_queue, 0, sizeof(s_playback_queue));
    s_queue_read_index = 0U;
    s_queue_write_index = 0U;
    s_capture_read_index = 0U;
    s_capture_write_index = 0U;
    s_playback_read_index = 0U;
    s_playback_write_index = 0U;
    s_capture_enabled = 0U;
    s_playback_enabled = 0U;
    s_requested_denoise = 1U;
    s_requested_voice_effect = 0U;
    audio_pipeline_init(
        &s_pipeline,
        AUDIO_SAMPLE_RATE_HZ,
        AUDIO_CHANNEL_COUNT,
        1U,
        0U);
    audio_prompt_tone_init(&s_prompt_tone, AUDIO_SAMPLE_RATE_HZ);

    /*
     * ADC 将麦克风信号转换为 PCM，DAC 再将 PCM 转换为模拟音频输出。
     * 参考录音机范例只打开 ADC，全双工模式需要同时打开 ADC 和 DAC。
     */
    (void)es8388_init();
    es8388_adda_cfg(1, 1);                      /* 同时打开 DAC 和 ADC。 */
    es8388_input_cfg(0);                        /* 选择麦克风输入通道。 */
    es8388_mic_gain(8);                         /* 使用最大麦克风 PGA 增益。                        这个太高了会放大噪音，我调低了 8-->8 */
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
                       AUDIO_RX_DMA_BUFFER_BYTES / 2U);

    i2s_tx_callback = audio_full_duplex_tx_callback;
    i2s_rx_callback = audio_full_duplex_rx_callback;

    i2s_play_start();                           /* 使用初始静音块启动发送 DMA。 */
    i2s_rec_start();                            /* 在共享时钟下启动麦克风采集。 */
}

void audio_full_duplex_set_realtime_denoise(uint8_t enabled)
{
    s_requested_denoise = enabled ? 1U : 0U;
}

void audio_full_duplex_set_realtime_voice_effect(uint8_t enabled)
{
    s_requested_voice_effect = enabled ? 1U : 0U;
}

void audio_full_duplex_capture_start(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
    s_capture_read_index = 0U;
    s_capture_write_index = 0U;
    s_capture_enabled = 1U;
    __set_PRIMASK(primask);
}

void audio_full_duplex_capture_stop(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
    s_capture_enabled = 0U;
    __set_PRIMASK(primask);
}

uint8_t audio_full_duplex_capture_read(uint8_t *block)
{
    if (s_capture_read_index == s_capture_write_index)
    {
        return 0U;
    }

    memcpy(block,
           s_capture_queue[s_capture_read_index].bytes,
           AUDIO_CAPTURE_BLOCK_BYTES);
    s_capture_read_index =
        (uint8_t)((s_capture_read_index + 1U) % AUDIO_CAPTURE_QUEUE_DEPTH);
    return 1U;
}

void audio_full_duplex_playback_start(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
    s_playback_enabled = 1U;
    __set_PRIMASK(primask);
}

void audio_full_duplex_playback_stop(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
    s_playback_enabled = 0U;
    s_playback_read_index = 0U;
    s_playback_write_index = 0U;
    s_queue_read_index = 0U;
    s_queue_write_index = 0U;
    __set_PRIMASK(primask);
}

uint8_t audio_full_duplex_playback_write(const uint8_t *block)
{
    uint8_t next_write =
        (uint8_t)((s_playback_write_index + 1U) % AUDIO_PLAYBACK_QUEUE_DEPTH);

    if (next_write == s_playback_read_index)
    {
        return 0U;
    }

    memcpy(s_playback_queue[s_playback_write_index].bytes,
           block,
           AUDIO_BLOCK_BYTES);
    s_playback_write_index = next_write;
    return 1U;
}

uint8_t audio_full_duplex_playback_full(void)
{
    uint8_t next_write =
        (uint8_t)((s_playback_write_index + 1U) % AUDIO_PLAYBACK_QUEUE_DEPTH);

    return (next_write == s_playback_read_index) ? 1U : 0U;
}

uint8_t audio_full_duplex_playback_empty(void)
{
    return (s_playback_read_index == s_playback_write_index) ? 1U : 0U;
}

void audio_full_duplex_prompt_request(void)
{
    audio_prompt_tone_request(&s_prompt_tone);
}
