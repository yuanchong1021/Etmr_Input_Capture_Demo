/**
 * @file    motion_ctrl.h
 * @brief   应用层：运动管理（按键语义、一键到位、点动、学习流程、防夹响应、安全停机）
 *
 * @details 每周期按优先级处理：
 *            1. 禁止条件（电压 / nFAULT / 热保护 / IGN-OFF / Hall 故障）→ 立即停机、锁键，必要时学习失败
 *            2. 双键同按 → 停止，直到两键均松开（SR-KEY-005）
 *            3. 运行监视：防夹触发、堵转、到位、点动松键、电机自行停止（超时）
 *            4. 按键事件：短按一键到位 / 长按点动 / 7s 重新学习 / 未学习时按下即点动
 *          输出 sys->motor.request，由 motor_ctrl 执行。
 */
#ifndef MOTION_CTRL_H
#define MOTION_CTRL_H

#include "sunroof_context.h"

/**
 * @brief         初始化运动管理：空闲、上电锁键（须先松开按键）、禁止运动。
 * @param[in,out] sys  全局上下文；写 sys->motion
 */
void MOTION_CTRL_Init(SunroofSystem_t *sys);

/**
 * @brief         运动管理周期任务（CFG_TASK_PERIOD_MS）。
 * @param[in,out] sys  全局上下文
 */
void MOTION_CTRL_Task(SunroofSystem_t *sys);

#endif /* MOTION_CTRL_H */
