/**
 ****************************************************************************************************
 * @file        audio_storage.c
 * @brief       WAV 文件记录、离线处理和播放。
 *
 * @details
 * 文件操作全部在非中断上下文执行。录音过程中先写入原始临时文件；停止录音后先扫描整段
 * 录音建立噪声模型，再执行第二遍高级降噪，并根据配置决定是否加入小黄人变声。
 *
 * WAV：Waveform Audio File Format，PCM 音频文件格式。
 * FatFs：面向嵌入式系统的 FAT/exFAT 文件系统库。
 * SDIO：Secure Digital Input/Output，SD 卡主机接口。
 * FIFO：First-In First-Out，先进先出缓冲。
 ****************************************************************************************************
 */

#include <string.h>

#include "./APP/audio_storage.h"
#include "./BSP/SDIO/sdio_sdcard.h"

#define AUDIO_STORAGE_SAMPLE_RATE       44100U
#define AUDIO_STORAGE_CHANNELS          2U
#define AUDIO_STORAGE_BITS_PER_SAMPLE   16U
#define AUDIO_STORAGE_WAV_HEADER_SIZE   44U

#define AUDIO_RAW_FINAL                 "0:/AUDIO_RAW.wav"
#define AUDIO_ADVANCED_FINAL            "0:/AUDIO_ADVANCED.wav"
#define AUDIO_RAW_TEMP                  "0:/AUDIO_RAW_TMP.wav"
#define AUDIO_ADVANCED_TEMP             "0:/AUDIO_ADVANCED_TMP.wav"

static void audio_storage_put_u16(uint8_t *destination, uint16_t value)
{
    /* WAV 按小端字节序保存整数，因此低字节放在前面。 */
    destination[0] = (uint8_t)(value & 0xFFU);
    destination[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void audio_storage_put_u32(uint8_t *destination, uint32_t value)
{
    /* 依次写入 32 位整数的四个小端字节。 */
    destination[0] = (uint8_t)(value & 0xFFU);
    destination[1] = (uint8_t)((value >> 8) & 0xFFU);
    destination[2] = (uint8_t)((value >> 16) & 0xFFU);
    destination[3] = (uint8_t)((value >> 24) & 0xFFU);
}

static void audio_storage_make_wav_header(uint8_t *header, uint32_t data_bytes)
{
    const uint16_t block_align =
        (uint16_t)(AUDIO_STORAGE_CHANNELS
                   * (AUDIO_STORAGE_BITS_PER_SAMPLE / 8U));
    const uint32_t byte_rate =
        AUDIO_STORAGE_SAMPLE_RATE * (uint32_t)block_align;

    /* RIFF 头描述文件总长度；WAVE 标识 PCM 音频容器。 */
    memcpy(&header[0], "RIFF", 4U);
    audio_storage_put_u32(&header[4], data_bytes + 36U);
    memcpy(&header[8], "WAVE", 4U);
    /* fmt 块描述 PCM 格式：采样率、位深和声道布局。 */
    memcpy(&header[12], "fmt ", 4U);
    audio_storage_put_u32(&header[16], 16U);
    audio_storage_put_u16(&header[20], 1U);
    audio_storage_put_u16(&header[22], AUDIO_STORAGE_CHANNELS);
    audio_storage_put_u32(&header[24], AUDIO_STORAGE_SAMPLE_RATE);
    audio_storage_put_u32(&header[28], byte_rate);
    audio_storage_put_u16(&header[32], block_align);
    audio_storage_put_u16(&header[34], AUDIO_STORAGE_BITS_PER_SAMPLE);
    /* data 块记录实际 PCM 字节数，录音结束时再回填。 */
    memcpy(&header[36], "data", 4U);
    audio_storage_put_u32(&header[40], data_bytes);
}

static uint8_t audio_storage_file_exists(const char *path)
{
    /* 只把普通文件视为录音；同名目录不能用于播放。 */
    FILINFO info;
    return (f_stat(path, &info) == FR_OK && (info.fattrib & AM_DIR) == 0U)
         ? 1U : 0U;
}

static FRESULT audio_storage_replace(const char *temporary, const char *final)
{
    /* FatFs 没有统一覆盖重命名接口，因此先删除旧文件再重命名临时文件。 */
    FRESULT result;

    if (audio_storage_file_exists(final))
    {
        result = f_unlink(final);
        if (result != FR_OK)
        {
            return result;
        }
    }

    return f_rename(temporary, final);
}

static audio_storage_process_result_t audio_storage_process_fail(
    audio_storage_t *storage)
{
    /* 任一文件错误都要关闭两个句柄并清除处理中间状态。 */
    (void)f_close(&storage->process_input);
    (void)f_close(&storage->process_output);
    storage->processing = 0U;
    storage->process_phase = AUDIO_STORAGE_PROCESS_ANALYZE;
    storage->pending_output_valid = 0U;
    storage->first_process_output = 0U;
    return AUDIO_STORAGE_PROCESS_ERROR;
}

uint8_t audio_storage_init(audio_storage_t *storage)
{
    /* 挂载卷 0；成功后清理上次异常退出遗留的临时文件。 */
    FRESULT result;

    memset(storage, 0, sizeof(audio_storage_t));
    result = f_mount(&storage->fs, "0:", 1U);

    if (result != FR_OK)
    {
        return 0U;
    }

    storage->sd_ready = 1U;

    /* 复位后清理上次未完成的临时文件。 */
    (void)f_unlink(AUDIO_RAW_TEMP);
    (void)f_unlink(AUDIO_ADVANCED_TEMP);

    audio_storage_refresh(storage);
    return 1U;
}

void audio_storage_refresh(audio_storage_t *storage)
{
    if (!storage->sd_ready)
    {
        storage->raw_exists = 0U;
        storage->advanced_exists = 0U;
        return;
    }

    storage->raw_exists = audio_storage_file_exists(AUDIO_RAW_FINAL);
    storage->advanced_exists =
        audio_storage_file_exists(AUDIO_ADVANCED_FINAL);
}

uint8_t audio_storage_is_ready(audio_storage_t *storage)
{
    return storage->sd_ready;
}

uint8_t audio_storage_exists(audio_storage_t *storage,
                             audio_storage_file_t file)
{
    return (file == AUDIO_STORAGE_FILE_RAW)
         ? storage->raw_exists : storage->advanced_exists;
}

uint8_t audio_storage_record_start(audio_storage_t *storage)
{
    FRESULT result;
    uint8_t header[AUDIO_STORAGE_WAV_HEADER_SIZE];
    UINT written;

    if (!storage->sd_ready || storage->recording
        || storage->processing || storage->playback_active)
    {
        return 0U;
    }

    /* 先创建临时 WAV，等待录音停止后再写入真实 data 长度。 */
    result = f_open(&storage->record_file,
                    AUDIO_RAW_TEMP,
                    FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK)
    {
        return 0U;
    }

    audio_storage_make_wav_header(header, 0U);
    result = f_write(&storage->record_file,
                     header,
                     sizeof(header),
                     &written);

    if ((result != FR_OK) || (written != sizeof(header)))
    {
        (void)f_close(&storage->record_file);
        return 0U;
    }

    storage->record_data_bytes = 0U;
    storage->recording = 1U;
    return 1U;
}

uint8_t audio_storage_record_write(audio_storage_t *storage,
                                   const uint8_t *block,
                                   uint32_t block_bytes)
{
    FRESULT result;
    UINT written;

    if (!storage->recording)
    {
        return 0U;
    }

    /* 4096 字节录音块减少未写盘数据进入 FatFs 缓冲区的次数。 */
    result = f_write(&storage->record_file,
                     block,
                     block_bytes,
                     &written);

    if ((result != FR_OK) || (written != block_bytes))
    {
        return 0U;
    }

    storage->record_data_bytes += block_bytes;
    return 1U;
}

uint8_t audio_storage_record_stop(audio_storage_t *storage)
{
    FRESULT result;
    uint8_t header[AUDIO_STORAGE_WAV_HEADER_SIZE];
    UINT written;

    if (!storage->recording)
    {
        return 0U;
    }

    /* 用实际 PCM 字节数生成最终头，然后同步并关闭文件。 */
    audio_storage_make_wav_header(header, storage->record_data_bytes);
    result = f_lseek(&storage->record_file, 0U);

    if (result == FR_OK)
    {
        result = f_write(&storage->record_file,
                         header,
                         sizeof(header),
                         &written);
    }

    if (result == FR_OK)
    {
        result = f_sync(&storage->record_file);
    }

    (void)f_close(&storage->record_file);
    storage->recording = 0U;
    return (result == FR_OK) ? 1U : 0U;
}

uint8_t audio_storage_process_start(audio_storage_t *storage,
                                    uint8_t apply_voice_effect)
{
    FRESULT result;

    if (!storage->sd_ready || storage->processing || storage->recording
        || storage->playback_active)
    {
        return 0U;
    }

    /*
     * 第一遍只打开 RAW 临时文件。高级降噪需要先扫描整段录音，
     * 建立各频点的背景噪声模型，第二遍才创建 ADVANCED 文件。
     */
    result = f_open(&storage->process_input, AUDIO_RAW_TEMP, FA_READ);
    if (result != FR_OK)
    {
        return 0U;
    }

    result = f_lseek(&storage->process_input, AUDIO_STORAGE_WAV_HEADER_SIZE);
    if (result != FR_OK)
    {
        (void)f_close(&storage->process_input);
        return 0U;
    }

    audio_offline_pipeline_init(&storage->offline_pipeline,
                                AUDIO_STORAGE_SAMPLE_RATE,
                                AUDIO_STORAGE_CHANNELS,
                                apply_voice_effect);
    audio_offline_pipeline_analysis_start(&storage->offline_pipeline);

    storage->process_phase = AUDIO_STORAGE_PROCESS_ANALYZE;
    storage->pending_output_valid = 0U;
    storage->first_process_output = 1U;
    storage->processed_data_bytes = 0U;
    storage->processing = 1U;
    return 1U;
}

/**
 * @brief  第一遍分析结束后重新打开 RAW，并创建第二遍的 ADVANCED 临时文件。
 * @retval 1 表示已切换到第二遍增强；0 表示文件或算法状态不完整。
 */
static uint8_t audio_storage_begin_enhance(audio_storage_t *storage)
{
    FRESULT result;
    uint8_t header[AUDIO_STORAGE_WAV_HEADER_SIZE];
    UINT written;

    if (!audio_offline_pipeline_analysis_finish(
            &storage->offline_pipeline))
    {
        return 0U;
    }

    /* 第一遍已经把 RAW 读到文件末尾，第二遍必须重新从头读取 PCM。 */
    (void)f_close(&storage->process_input);
    result = f_open(&storage->process_input, AUDIO_RAW_TEMP, FA_READ);
    if (result != FR_OK)
    {
        return 0U;
    }

    result = f_lseek(&storage->process_input,
                     AUDIO_STORAGE_WAV_HEADER_SIZE);
    if (result != FR_OK)
    {
        return 0U;
    }

    result = f_open(&storage->process_output,
                    AUDIO_ADVANCED_TEMP,
                    FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK)
    {
        return 0U;
    }

    audio_storage_make_wav_header(header, 0U);
    result = f_write(&storage->process_output,
                     header,
                     sizeof(header),
                     &written);
    if ((result != FR_OK) || (written != sizeof(header)))
    {
        return 0U;
    }

    storage->process_phase = AUDIO_STORAGE_PROCESS_ENHANCE;
    storage->pending_output_valid = 0U;
    storage->first_process_output = 1U;
    storage->processed_data_bytes = 0U;
    return 1U;
}

audio_storage_process_result_t audio_storage_process_step(
    audio_storage_t *storage)
{
    UINT bytes_read;
    UINT written;
    FRESULT result;
    uint8_t header[AUDIO_STORAGE_WAV_HEADER_SIZE];

    if (!storage->processing)
    {
        return AUDIO_STORAGE_PROCESS_ERROR;
    }

    /*
     * 第一遍只分析 PCM，不生成输出。读到文件末尾后冻结噪声模型，
     * 再切到第二遍增强；两个阶段共用同一个 processing 状态。
     */
    if (storage->process_phase == AUDIO_STORAGE_PROCESS_ANALYZE)
    {
        result = f_read(&storage->process_input,
                        storage->process_input_block,
                        AUDIO_STORAGE_BLOCK_BYTES,
                        &bytes_read);
        if (result != FR_OK)
        {
            return audio_storage_process_fail(storage);
        }

        if (bytes_read == AUDIO_STORAGE_BLOCK_BYTES)
        {
            audio_offline_pipeline_analyze(
                &storage->offline_pipeline,
                (const int16_t *)storage->process_input_block,
                AUDIO_STORAGE_BLOCK_BYTES /
                (2U * AUDIO_STORAGE_CHANNELS));
            return AUDIO_STORAGE_PROCESS_BUSY;
        }

        if ((bytes_read != 0U) ||
            !audio_storage_begin_enhance(storage))
        {
            return audio_storage_process_fail(storage);
        }

        return AUDIO_STORAGE_PROCESS_BUSY;
    }

    /* 第二遍每次读取 1024 字节，送入“高级降噪 -> 可选变声”算法管线。 */
    result = f_read(&storage->process_input,
                    storage->process_input_block,
                    AUDIO_STORAGE_BLOCK_BYTES,
                    &bytes_read);
    if (result != FR_OK)
    {
        return audio_storage_process_fail(storage);
    }

    if (bytes_read == AUDIO_STORAGE_BLOCK_BYTES)
    {
        audio_offline_pipeline_process(
            &storage->offline_pipeline,
            (const int16_t *)storage->process_input_block,
            (int16_t *)storage->process_output_block,
            AUDIO_STORAGE_BLOCK_BYTES / (2U * AUDIO_STORAGE_CHANNELS));

        /*
         * 频谱降噪需要一块历史数据，因此第一块输出只用于建立重叠状态，
         * 从第二块开始写入 ADVANCED 文件。
         */
        if (storage->first_process_output)
        {
            storage->first_process_output = 0U;
            return AUDIO_STORAGE_PROCESS_BUSY;
        }

        if (!storage->pending_output_valid)
        {
            memcpy(storage->pending_output,
                   storage->process_output_block,
                   AUDIO_STORAGE_BLOCK_BYTES);
            storage->pending_output_valid = 1U;
            return AUDIO_STORAGE_PROCESS_BUSY;
        }
        else
        {
            result = f_write(&storage->process_output,
                             storage->pending_output,
                             AUDIO_STORAGE_BLOCK_BYTES,
                             &written);
            if ((result != FR_OK) || (written != AUDIO_STORAGE_BLOCK_BYTES))
            {
                return audio_storage_process_fail(storage);
            }

            storage->processed_data_bytes += AUDIO_STORAGE_BLOCK_BYTES;
        }

        memcpy(storage->pending_output,
               storage->process_output_block,
               AUDIO_STORAGE_BLOCK_BYTES);
        return AUDIO_STORAGE_PROCESS_BUSY;
    }

    /* 非整块尾数据不属于本项目固定 16 位双声道格式。 */
    if (bytes_read != 0U)
    {
        return audio_storage_process_fail(storage);
    }

    if (!storage->pending_output_valid && storage->first_process_output)
    {
        return audio_storage_process_fail(storage);
    }

    /* EOF 后处理一个人工静音块，冲刷降噪器的重叠缓存。 */
    memset(storage->process_input_block, 0, AUDIO_STORAGE_BLOCK_BYTES);
    audio_offline_pipeline_process(
        &storage->offline_pipeline,
        (const int16_t *)storage->process_input_block,
        (int16_t *)storage->process_output_block,
        AUDIO_STORAGE_BLOCK_BYTES / (2U * AUDIO_STORAGE_CHANNELS));

    if (storage->pending_output_valid)
    {
        result = f_write(&storage->process_output,
                         storage->pending_output,
                         AUDIO_STORAGE_BLOCK_BYTES,
                         &written);
        if ((result != FR_OK) || (written != AUDIO_STORAGE_BLOCK_BYTES))
        {
            return audio_storage_process_fail(storage);
        }

        storage->processed_data_bytes += AUDIO_STORAGE_BLOCK_BYTES;
    }

    result = f_write(&storage->process_output,
                     storage->process_output_block,
                     AUDIO_STORAGE_BLOCK_BYTES,
                     &written);
    if ((result != FR_OK) || (written != AUDIO_STORAGE_BLOCK_BYTES))
    {
        return audio_storage_process_fail(storage);
    }

    storage->processed_data_bytes += AUDIO_STORAGE_BLOCK_BYTES;

    audio_storage_make_wav_header(header, storage->processed_data_bytes);
    result = f_lseek(&storage->process_output, 0U);
    if (result == FR_OK)
    {
        result = f_write(&storage->process_output,
                         header,
                         sizeof(header),
                         &written);
    }
    if (result == FR_OK)
    {
        result = f_sync(&storage->process_output);
    }

    (void)f_close(&storage->process_input);
    (void)f_close(&storage->process_output);

    if (result != FR_OK)
    {
        storage->processing = 0U;
        return AUDIO_STORAGE_PROCESS_ERROR;
    }

    /* 两个临时文件处理完成后才替换正式文件，减少中途失败暴露。 */
    if ((audio_storage_replace(AUDIO_RAW_TEMP, AUDIO_RAW_FINAL) != FR_OK)
        || (audio_storage_replace(AUDIO_ADVANCED_TEMP,
                                  AUDIO_ADVANCED_FINAL) != FR_OK))
    {
        storage->processing = 0U;
        return AUDIO_STORAGE_PROCESS_ERROR;
    }

    storage->processing = 0U;
    storage->pending_output_valid = 0U;
    storage->first_process_output = 0U;
    audio_storage_refresh(storage);
    return AUDIO_STORAGE_PROCESS_DONE;
}

uint8_t audio_storage_playback_start(audio_storage_t *storage,
                                     audio_storage_file_t file)
{
    const char *path;
    FSIZE_t size;
    FRESULT result;

    if (!storage->sd_ready || storage->recording || storage->processing
        || storage->playback_active)
    {
        return 0U;
    }

    path = (file == AUDIO_STORAGE_FILE_RAW)
         ? AUDIO_RAW_FINAL : AUDIO_ADVANCED_FINAL;

    /* 正式录音都使用固定 44 字节 PCM WAV 头，当前读取从 data 起始处开始。 */
    result = f_open(&storage->playback_file, path, FA_READ);
    if (result != FR_OK)
    {
        return 0U;
    }

    size = f_size(&storage->playback_file);
    if (size <= AUDIO_STORAGE_WAV_HEADER_SIZE)
    {
        (void)f_close(&storage->playback_file);
        return 0U;
    }

    result = f_lseek(&storage->playback_file,
                     AUDIO_STORAGE_WAV_HEADER_SIZE);
    if (result != FR_OK)
    {
        (void)f_close(&storage->playback_file);
        return 0U;
    }

    storage->playback_remaining =
        (uint32_t)(size - AUDIO_STORAGE_WAV_HEADER_SIZE);
    storage->playback_active = 1U;
    return 1U;
}

audio_storage_play_result_t audio_storage_playback_read(
    audio_storage_t *storage,
    uint8_t *block)
{
    UINT bytes_read;
    FRESULT result;

    if (!storage->playback_active)
    {
        return AUDIO_STORAGE_PLAY_ERROR;
    }

    if (storage->playback_remaining == 0U)
    {
        return AUDIO_STORAGE_PLAY_EOF;
    }

    if (storage->playback_remaining < AUDIO_STORAGE_BLOCK_BYTES)
    {
        return AUDIO_STORAGE_PLAY_ERROR;
    }

    result = f_read(&storage->playback_file,
                    block,
                    AUDIO_STORAGE_BLOCK_BYTES,
                    &bytes_read);
    if ((result != FR_OK) || (bytes_read != AUDIO_STORAGE_BLOCK_BYTES))
    {
        return AUDIO_STORAGE_PLAY_ERROR;
    }

    storage->playback_remaining -= AUDIO_STORAGE_BLOCK_BYTES;
    return AUDIO_STORAGE_PLAY_BLOCK;
}

void audio_storage_playback_stop(audio_storage_t *storage)
{
    if (storage->playback_active)
    {
        (void)f_close(&storage->playback_file);
    }

    storage->playback_active = 0U;
    storage->playback_remaining = 0U;
}
