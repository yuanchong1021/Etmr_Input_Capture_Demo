/**
 * @file    pwr_mgr.h
 * @brief   应用层：电源 / 休眠唤醒状态机（SR-PWR-101~106）
 *
 * @details
 *   [INIT] ─IGN 滤波建立─┬─ON──► [WAKEUP] ─驱动就绪─► [ACTIVE]
 *                        └─OFF─► [PRE_SLEEP]              │ IGN-OFF
 *                                   ▲  │ IGN-ON           ▼
 *                                   └──┼──────────── [PRE_SLEEP]
 *                                      ▼ 电机停止 + 计数稳定 + 保存 NVM
 *                                   [SLEEP]：nSLEEP=0，关外设，MCU 休眠；IGN-ON 唤醒后软复位
 *
 * 电源为常电（KL30），上电时 IGN 为 OFF 则直接进入休眠流程。
 */
#ifndef PWR_MGR_H
#define PWR_MGR_H

#include "sunroof_context.h"

/**
 * @brief         初始化电源状态机，进入 PWR_INIT。
 * @param[in,out] sys  全局上下文
 */
void PWR_MGR_Init(SunroofSystem_t *sys);

/**
 * @brief         电源状态机周期任务（CFG_TASK_PERIOD_MS）。
 * @details       根据滤波后的 IGN、驱动就绪状态、电机与 Hall 状态推进状态机，
 *                满足休眠条件时调用 HAL_PWR_EnterSleep()（不返回）。
 * @param[in,out] sys  全局上下文；写 sys->power.mode / t_ign_off_ms
 */
void PWR_MGR_Task(SunroofSystem_t *sys);

#endif /* PWR_MGR_H */
