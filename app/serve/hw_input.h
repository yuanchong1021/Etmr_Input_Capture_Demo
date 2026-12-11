/**
 * @file    hw_input.h
 * @brief   服务层：硬线输入采样（按键 A/B + IGN）
 *
 * @details 按键：积分消抖（SR-KEY-002），生成按下/松开/短按/长按事件（SR-KEY-003/004），
 *                持续按下超过 CFG_KEY_STUCK_MS 判卡死，忽略到松开。
 *          IGN ：CFG_IGN_FILTER_MS 稳定后更新 ign_on（SR-PWR-101），首次稳定前 ign_valid = false。
 *          应用层只读 sys->input / sys->power.ign_*，不直接碰 GPIO。
 */
#ifndef HW_INPUT_H
#define HW_INPUT_H

#include "sunroof_context.h"

/**
 * @brief         初始化按键与 IGN 采样状态。
 * @details       绑定按键逻辑引脚，清除消抖计数与输出状态，记录 IGN 初始原始电平，
 *                并把 ign_valid 置 false（等待首次滤波建立）。
 * @param[in,out] sys  全局上下文；写 sys->input、sys->power.ign_valid / ign_on
 */
void HW_INPUT_Init(SunroofSystem_t *sys);

/**
 * @brief         周期任务（CFG_TASK_PERIOD_MS）：每周期先清事件再重新生成。
 * @details       依次更新按键 A、按键 B 与 IGN。按键事件位只在产生的那一个周期有效。
 * @param[in,out] sys  全局上下文
 */
void HW_INPUT_Task(SunroofSystem_t *sys);

#endif /* HW_INPUT_H */
