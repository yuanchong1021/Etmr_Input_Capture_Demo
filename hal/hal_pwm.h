/**
 * @file    hal_pwm.h
 * @brief   HAL 层：H 桥 PWM 输出（MPWM0 CH4 = PWMA，CH5 = PWMB）
 *
 * @details 占空比单位为千分比（0~1000）。0 = 恒低（MPQ6528 该相下管导通），
 *          1000 = 恒高（该相上管导通）。频率由 mpwm_config.c 固定为 20kHz。
 *          本模块只负责占空比换算与装载，不关心方向，方向逻辑在 motor_drv 中。
 */
#ifndef HAL_PWM_H
#define HAL_PWM_H

#include "types.h"

/** 逻辑 PWM 通道 */
typedef enum {
    HAL_PWM_A = 0,          /**< PWMA */
    HAL_PWM_B,              /**< PWMB */
    HAL_PWM_COUNT           /**< 通道总数（用于数组长度与越界检查） */
} hal_pwm_ch_t;

/**
 * @brief   启动两路 PWM 计数器，占空比清零（Board_Init 已完成 MPWM 初始化）。
 * @note    可重复调用：休眠流程 HAL_PWM_Stop 停止计数器后，唤醒时再调用本函数重新启动。
 */
void HAL_PWM_Init(void);

/**
 * @brief      设置占空比（千分比），立即软件触发装载。
 * @param[in]  ch       逻辑通道；越界时忽略
 * @param[in]  duty_pm  占空比，千分比 0 ~ 1000，≥1000 按 100% 处理
 */
void HAL_PWM_SetDuty(hal_pwm_ch_t ch, u16 duty_pm);

/**
 * @brief   两路占空比置 0 并停止计数器（休眠前调用），输出保持低电平。
 */
void HAL_PWM_Stop(void);

#endif /* HAL_PWM_H */
