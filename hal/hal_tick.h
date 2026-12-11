/**
 * @file    hal_tick.h
 * @brief   HAL 层：系统时基（1 ms）与延时
 *
 * @details LPTMR0 每 1 ms 中断一次（lptmr_config.c：FIRC 48MHz / 2，比较值 23999），
 *          中断由本模块安装（HAL_TICK_Init），中断内累加毫秒计数。
 *          所有超时判断请使用 HAL_TICK_ElapsedMs() 求差值，对 32 位回绕安全。
 */
#ifndef HAL_TICK_H
#define HAL_TICK_H

#include "types.h"

/**
 * @brief   初始化并启动 LPTMR0（安装中断），Board_Init 之后调用。
 * @note    毫秒计数清零；应最先于其它依赖时基的模块初始化。
 */
void HAL_TICK_Init(void);

/**
 * @brief   停止 LPTMR0 中断（休眠前调用）。
 * @note    停止后 HAL_TICK_GetMs() 不再增长，HAL_TICK_DelayMs() 不可用。
 */
void HAL_TICK_Stop(void);

/**
 * @brief   获取自上电的毫秒数。
 * @return  毫秒计数（约 49.7 天回绕一次）
 */
u32  HAL_TICK_GetMs(void);

/**
 * @brief      计算自 start 起经过的毫秒数。
 * @param[in]  start  起点时刻（HAL_TICK_GetMs() 的返回值）
 * @return     经过的毫秒数（无符号差值，回绕安全）
 */
u32  HAL_TICK_ElapsedMs(u32 start);

/**
 * @brief      阻塞毫秒延时。
 * @param[in]  ms  延时毫秒数
 * @note       依赖 LPTMR 中断推进计数，需中断已使能；仅初始化 / 休眠流程使用。
 */
void HAL_TICK_DelayMs(u32 ms);

/**
 * @brief      阻塞微秒延时（空循环）。
 * @param[in]  us  延时微秒数
 * @note       按内核时钟估算循环次数，实际延时只会偏长；不依赖中断，时基停止后亦可用。
 */
void HAL_TICK_DelayUs(u32 us);

#endif /* HAL_TICK_H */
