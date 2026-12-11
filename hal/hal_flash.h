/**
 * @file    hal_flash.h
 * @brief   HAL 层：D-Flash 擦写（EFM，同步方式）
 *
 * @details D-Flash: 0x1000_0000 ~ 0x1000_2FFF，扇区 512B，写单元 8B。
 *          本模块对 SDK 的 FLASH_DRV 做薄封装，统一返回码为 ret_t，并在擦写期间
 *          关全局中断。记录格式、扇区轮转等业务逻辑在服务层 nvm_mgr 中实现。
 *
 * @note    所有擦写接口都是阻塞的（擦除一个扇区需数 ms），只允许在电机停止时调用。
 */
#ifndef HAL_FLASH_H
#define HAL_FLASH_H

#include "types.h"

/** D-Flash 扇区大小（字节），擦除的最小单位 */
#define HAL_FLASH_SECTOR_SIZE   (0x200U)
/** D-Flash 编程单元（字节），编程地址和长度都必须是它的整数倍 */
#define HAL_FLASH_WRITE_UNIT    (8U)

/**
 * @brief   初始化 Flash 驱动（EFM）。
 * @details 使用 SDK 生成的 flash_config0 初始化 Flash 控制器。
 */
void  HAL_FLASH_Init(void);

/**
 * @brief      擦除一个扇区（addr 需扇区对齐）。阻塞数 ms。
 * @param[in]  addr  扇区起始地址，必须是 HAL_FLASH_SECTOR_SIZE 的整数倍
 * @return     操作结果
 * @retval     RET_OK     擦除成功
 * @retval     RET_PARAM  地址未按扇区对齐
 * @retval     RET_ERR    驱动返回失败
 * @note       擦除期间全局中断关闭，中断响应会延迟数 ms。
 */
ret_t HAL_FLASH_EraseSector(u32 addr);

/**
 * @brief      编程（addr/len 需 8B 对齐，data 需 4B 对齐，目标区已擦除）。
 * @param[in]  addr  目标地址，HAL_FLASH_WRITE_UNIT 对齐
 * @param[in]  data  源数据指针，4 字节对齐
 * @param[in]  len   写入长度（字节），HAL_FLASH_WRITE_UNIT 的整数倍且不为 0
 * @return     操作结果
 * @retval     RET_OK     编程成功
 * @retval     RET_PARAM  地址 / 长度 / 指针对齐不满足要求
 * @retval     RET_ERR    驱动返回失败
 * @note       不做回读校验，校验由调用方（nvm_mgr）完成。
 */
ret_t HAL_FLASH_Program(u32 addr, const void *data, u32 len);

/**
 * @brief      读（直接内存映射读取）。
 * @param[in]  addr  源地址（D-Flash 映射地址）
 * @param[out] data  目标缓冲区
 * @param[in]  len   读取长度（字节）
 * @note       D-Flash 可直接按内存访问，本函数即 memcpy，不做参数检查。
 */
void  HAL_FLASH_Read(u32 addr, void *data, u32 len);

#endif /* HAL_FLASH_H */
