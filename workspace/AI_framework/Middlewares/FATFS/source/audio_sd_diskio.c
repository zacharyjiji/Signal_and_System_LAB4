/**
 ****************************************************************************************************
 * @file        audio_sd_diskio.c
 * @brief       本项目专用的 SD 卡 FatFs 底层接口。
 *
 * @details
 * 只使用 SD 卡卷 0，不编译外部 NOR Flash 文件系统、USMART 或调试串口依赖。
 ****************************************************************************************************
 */

#include "./FATFS/source/diskio.h"
#include "./FATFS/source/ff.h"
#include "./BSP/SDIO/sdio_sdcard.h"

#define AUDIO_SD_DRIVE   0U

DSTATUS disk_status(BYTE pdrv)
{
    return (pdrv == AUDIO_SD_DRIVE) ? 0U : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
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
    if ((pdrv != AUDIO_SD_DRIVE) || (buff == 0) || (count == 0U))
    {
        return RES_PARERR;
    }

    return (sd_write_disk((uint8_t *)buff, sector, count) == 0U)
         ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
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
    return 0U;
}
