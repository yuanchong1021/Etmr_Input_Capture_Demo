/**
 * @file    motor_ctrl.h
 * @brief   应用层：电机状态机（软起、电压补偿、刹车、换向等待、运行超时）
 *
 * @details 读 sys->motor.request（motion_ctrl 写），经 motor_drv 下发桥臂，
 *          把实际方向 / 状态 / 停机原因写回 sys->motor。
 *
 *            [IDLE] ─request≠STOP 且换向等待满─► [STARTING] ─软起满─► [RUNNING]
 *              ▲                                     │ STOP / 反向            │ STOP / 反向 / 超时
 *              └──────── 刹车保持满 ──────────── [BRAKING] ◄─────────────────┘
 *              ▲
 *              └── 驱动恢复 ── [FAULT] ◄── nFAULT（任意状态）
 */
#ifndef MOTOR_CTRL_H
#define MOTOR_CTRL_H

#include "sunroof_context.h"

/**
 * @brief         初始化电机状态机：停止、桥臂高阻、换向等待视为已满足。
 * @param[in,out] sys  全局上下文；写 sys->motor
 */
void MOTOR_CTRL_Init(SunroofSystem_t *sys);

/**
 * @brief         周期任务（CFG_TASK_PERIOD_MS）。
 * @details       按 sys->motor.request 推进状态机：起动（含换向等待）、软起斜坡、
 *                运行超时、刹车保持、驱动故障进入 / 退出。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_CTRL_Task(SunroofSystem_t *sys);

/**
 * @brief         立即刹车停机（运行中调用；记录原因、清请求）。
 * @param[in,out] sys     全局上下文
 * @param[in]     reason  停机原因
 * @note          非运行状态调用只清请求；FAULT 状态下不改变输出。
 */
void MOTOR_CTRL_Stop(SunroofSystem_t *sys, stop_reason_t reason);

/**
 * @brief      电压补偿后的目标占空比（千分比）。
 * @details    使能补偿时 duty = Veff_target / Vbat，限幅到 CFG_MOTOR_DUTY_MAX_PM；
 *             电压为 0（尚未采样）时取上限；未使能补偿时返回固定占空比。
 * @param[in]  sys  全局上下文（只读）
 * @return     目标占空比（千分比）
 */
u16  MOTOR_CTRL_TargetDuty(const SunroofSystem_t *sys);

#endif /* MOTOR_CTRL_H */
