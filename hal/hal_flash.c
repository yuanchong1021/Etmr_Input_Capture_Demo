/**
 * @file    hal_flash.c
 * @brief   HAL 层：D-Flash 擦写实现
 *
 * @details 只在电机停止时调用（擦除期间 CPU 可能等待），擦写过程关全局中断，
 *          避免中断服务读 P-Flash 与 EFM 命令冲突【读写并行能力待芯片手册确认】。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_flash.h"
#include "cfg_board.h"
#include "flash_config.h"
#include "interrupt_manager.h"
#include <stdint.h>
#include <string.h>

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief   初始化 Flash 驱动（EFM）。
 * @details 使用 flash_config0 及其状态结构初始化；返回值忽略（配置为静态常量）。
 */
void HAL_FLASH_Init(void)
{
    (void)FLASH_DRV_Init(BOARD_FLASH_INSTANCE, &flash_config0, &flash_config0_State);
}

/**
 * @brief      擦除一个扇区。
 * @param[in]  addr  扇区起始地址（需扇区对齐）
 * @retval     RET_OK     擦除成功
 * @retval     RET_PARAM  地址未对齐
 * @retval     RET_ERR    驱动返回失败
 */
ret_t HAL_FLASH_EraseSector(u32 addr)
{
    status_t st;    /* SDK 驱动返回状态 */

    /* 参数检查：必须按扇区对齐 */
    if ((addr % HAL_FLASH_SECTOR_SIZE) != 0U)
    {
        return RET_PARAM;
    }
    /* 擦除期间关全局中断，防止中断服务访问 Flash 与 EFM 命令冲突 */
    INT_SYS_DisableIRQGlobal();
    st = FLASH_DRV_EraseSector(BOARD_FLASH_INSTANCE, addr, HAL_FLASH_SECTOR_SIZE);
    INT_SYS_EnableIRQGlobal();
    /* 将 SDK 状态码转换为工程统一返回码 */
    return (st == STATUS_SUCCESS) ? RET_OK : RET_ERR;
}

/**
 * @brief      编程一段数据。
 * @param[in]  addr  目标地址（8B 对齐）
 * @param[in]  data  源数据（4B 对齐）
 * @param[in]  len   长度（8B 整数倍，非 0）
 * @retval     RET_OK     编程成功
 * @retval     RET_PARAM  对齐或长度不满足要求
 * @retval     RET_ERR    驱动返回失败
 */
ret_t HAL_FLASH_Program(u32 addr, const void *data, u32 len)
{
    status_t st;    /* SDK 驱动返回状态 */

    /* 参数检查：地址 / 长度按写单元对齐、长度非 0、源指针 4 字节对齐 */
    if (((addr % HAL_FLASH_WRITE_UNIT) != 0U) || ((len % HAL_FLASH_WRITE_UNIT) != 0U) ||
        (len == 0U) || ((((uintptr_t)data) & 0x3U) != 0U))
    {
        return RET_PARAM;
    }
    /* 编程期间关全局中断（原因同擦除） */
    INT_SYS_DisableIRQGlobal();
    st = FLASH_DRV_Program(BOARD_FLASH_INSTANCE, addr, len, data);
    INT_SYS_EnableIRQGlobal();
    return (st == STATUS_SUCCESS) ? RET_OK : RET_ERR;
}

/**
 * @brief      读取 D-Flash 数据（内存映射直接拷贝）。
 * @param[in]  addr  源地址
 * @param[out] data  目标缓冲区
 * @param[in]  len   长度（字节）
 */
void HAL_FLASH_Read(u32 addr, void *data, u32 len)
{
    (void)memcpy(data, (const void *)addr, len);
}
