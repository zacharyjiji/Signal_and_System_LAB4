/**
 ****************************************************************************************************
 * @file        audio_sd_diskio.c
 * @brief       本项目专用的 SD 卡 FatFs 底层接口。
 *
 * @details
 * 只使用 SD 卡卷 0，不编译外部 NOR Flash 文件系统、USMART 或调试串口依赖。
 * SDIO：Secure Digital Input/Output，SD 卡主机接口。
 * LBA：Logical Block Address，逻辑扇区地址。
 * FATFS 通过本文件的 disk_read/disk_write 访问物理 SD 卡。
 ****************************************************************************************************
 */

#include "./FATFS/source/diskio.h"
#include "./FATFS/source/ff.h"
#include "./BSP/SDIO/sdio_sdcard.h"

#define AUDIO_SD_DRIVE   0U

DSTATUS disk_status(BYTE pdrv)
{
    /* 当前工程只提供一个 SD 卡物理驱动器。 */
    return (pdrv == AUDIO_SD_DRIVE) ? 0U : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    /* FatFs 挂载时调用，实际初始化 SDIO 卡和四线总线。 */
    if (pdrv != AUDIO_SD_DRIVE)
    {
        return STA_NOINIT;
    }

    return (sd_init() == 0U) ? 0U : STA_NOINIT;
}

DRESULT disk_read(BYTE pdrv,
                  BYTE *buff,
                  DWORD sector,
                  UINT count)
{
    /* 把 FatFs 的扇区读请求转交给 BSP 层 SDIO 驱动。 */
    if ((pdrv != AUDIO_SD_DRIVE) || (buff == 0) || (count == 0U))
    {
        return RES_PARERR;
    }

    return (sd_read_disk(buff, sector, count) == 0U)
         ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv,
                   const BYTE *buff,
                   DWORD sector,
                   UINT count)
{
    /* 把 PCM/WAV 元数据写入请求转交给 BSP 层 SDIO 驱动。 */
    if ((pdrv != AUDIO_SD_DRIVE) || (buff == 0) || (count == 0U))
    {
        return RES_PARERR;
    }

    return (sd_write_disk((uint8_t *)buff, sector, count) == 0U)
         ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    /* 向 FatFs 提供扇区大小、容量和同步命令。 */
    if (pdrv != AUDIO_SD_DRIVE)
    {
        return RES_PARERR;
    }

    switch (cmd)
    {
        case CTRL_SYNC:
            return RES_OK;

        case GET_SECTOR_COUNT:
            *(DWORD *)buff = g_sd_card_info_handle.LogBlockNbr;
            return RES_OK;

        case GET_SECTOR_SIZE:
            *(WORD *)buff = 512U;
            return RES_OK;

        case GET_BLOCK_SIZE:
            *(WORD *)buff = 512U;
            return RES_OK;

        default:
            return RES_PARERR;
    }
}

DWORD get_fattime(void)
{
    /* 当前板级未提供有效 RTC 时间，因此文件时间戳固定为零。 */
    return 0U;
}
