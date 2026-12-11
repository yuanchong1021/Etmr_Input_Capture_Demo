/**
 * @file    hal_hall.h
 * @brief   HAL 层：Hall 边沿捕获（eTMR0 CH0/CH1 双边沿输入捕获）
 *
 * @details 每个 Hall 边沿进一次中断：读取捕获时间戳（1us 分辨率，16 bit 回绕）
 *          和两路 Hall 当前电平，经注册的回调交给服务层（hall_sensor）做正交解码。
 *          本模块自行安装 eTMR0 通道中断（替代 SDK 的测量型中断处理）。
 *
 * @note    回调在中断上下文执行，必须短小、不可阻塞。
 */
#ifndef HAL_HALL_H
#define HAL_HALL_H

#include "types.h"

/**
 * @brief   Hall 边沿回调函数类型（中断上下文）。
 * @param   ch      触发的通道：0 = HALL_01，1 = HALL_02
 * @param   t_us    捕获时间戳（us，16 bit 回绕）
 * @param   levels  两路当前电平：bit0 = HALL_01，bit1 = HALL_02
 */
typedef void (*hal_hall_cb_t)(u8 ch, u16 t_us, u8 levels);

/**
 * @brief      安装中断、启动 eTMR0 计数（Board_Init 已做 eTMR 与输入捕获初始化）。
 * @details    登记回调 → 清通道标志 → 安装自定义 ISR → 使能两路通道中断 →
 *             使能 NVIC 中断 → 启动计数器。
 * @param[in]  cb  边沿回调，可为 NULL（此时只清标志，不上报）
 */
void HAL_HALL_Init(hal_hall_cb_t cb);

/**
 * @brief   读两路 Hall 当前电平（bit0 = HALL_01，bit1 = HALL_02）。
 * @return  两路电平组合值（0 ~ 3）
 * @note    读取的是 eTMR 通道输入状态寄存器 IOSTS，与中断中使用的电平来源一致。
 */
u8   HAL_HALL_ReadLevels(void);

/**
 * @brief   关闭捕获中断与计数器（休眠前调用）。
 */
void HAL_HALL_Stop(void);

#endif /* HAL_HALL_H */
