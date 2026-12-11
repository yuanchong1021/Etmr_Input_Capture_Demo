/**
 * @file    vbat_sense.h
 * @brief   服务层：电源电压采样与工作电压判定（SR-PWR-001~005）
 *
 * @details 每 5ms 采样一次 ADC0_SE4，一阶滤波得到 vbat_mv；
 *          电压越限持续 CFG_VBAT_FILTER_MS 判异常，回到 [UV+回差, OV−回差] 持续同样时间才恢复。
 *          输出 sys->power.vbat_mv / volt_state / volt_ok / vbat_sat / vstep。
 */
#ifndef VBAT_SENSE_H
#define VBAT_SENSE_H

#include "sunroof_context.h"

/**
 * @brief         初始化电压采样（含 ADC 初始化）。
 * @details       清滤波器、计数器与阶跃检测历史；电压状态置 VOLT_INVALID、volt_ok = false，
 *                首次确认正常前禁止运动。
 * @param[in,out] sys  全局上下文
 */
void VBAT_SENSE_Init(SunroofSystem_t *sys);

/**
 * @brief         电压采样周期任务（CFG_TASK_PERIOD_MS）。
 * @details       采样 → 换算 mV → 一阶滤波 → 阶跃检测 → 越限 / 恢复判定（带时间确认与回差）。
 *                ADC 连续失败 CFG_VBAT_ADC_ERR_MAX 次判电压无效。
 * @param[in,out] sys  全局上下文
 */
void VBAT_SENSE_Task(SunroofSystem_t *sys);

/**
 * @brief   关闭 ADC（休眠前调用）。
 */
void VBAT_SENSE_Deinit(void);

/**
 * @brief      ADC 原始值 → 电源电压（mV），供单元测试。
 * @param[in]  raw  12 bit ADC 原始值
 * @return     电源电压（mV），超过 65535 时饱和为 0xFFFF
 */
u16  VBAT_SENSE_RawToMv(u16 raw);

#endif /* VBAT_SENSE_H */
