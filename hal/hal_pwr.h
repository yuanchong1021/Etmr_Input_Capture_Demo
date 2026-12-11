/**
 * @file    hal_pwr.h
 * @brief   HAL 层：MCU 低功耗（休眠 / IGN 唤醒）
 *
 * @details 进入休眠前，上层已经：停电机、MPQ6528 nSLEEP=0、保存 NVM、关闭 PWM/Hall/ADC。
 *          本模块：关时基中断 → 配置 IGN 引脚中断 → WFI。被 IGN 有效沿唤醒且电平确认后
 *          执行软件复位，以完整的上电流程重新初始化（SR-PWR-101）。
 */
#ifndef HAL_PWR_H
#define HAL_PWR_H

#include "types.h"

/**
 * @brief   进入休眠，直到 IGN 有效后软复位（不返回）。
 * @details 1. 关全局中断，停止 1 ms 时基；
 *          2. 把 IGN 引脚配置为有效沿中断，作为唯一唤醒源（按键不唤醒，SR-PWR-104）；
 *          3. 按 BOARD_SLEEP_DEEP 选择 Sleep / DeepSleep，执行 WFI；
 *          4. 唤醒后对 IGN 做 20 ms 电平确认，抖动则继续休眠；
 *          5. 确认有效后执行软件复位。
 * @note    调用前上层必须已完成停机、保存和外设关闭；本函数永不返回。
 */
void HAL_PWR_EnterSleep(void);

#endif /* HAL_PWR_H */
