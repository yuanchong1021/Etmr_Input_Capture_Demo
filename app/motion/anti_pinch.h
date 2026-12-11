/**
 * @file    anti_pinch.h
 * @brief   应用层：关闭方向防夹（SR-AP-001~011）
 *
 * @details 负载指标：Hall 周期 P（电机变慢 ⇒ P 变大），按等效电压 Veff = Vbat × 占空比 归一化：
 *              Pn = P × Veff / Vref
 *          判定：快速滤波 Pf 相对自适应基准 Pb 的偏差 e = (Pf − Pb) / Pb（‰）
 *              - Pb 只在 e 小于跟随带时以 1/32 缓慢跟随 → 密封条/低温/老化等缓慢增加不误触发（SR-AP-003/004）
 *              - e 超过噪声带的部分积分，积分超阈值 → 夹持
 *              - e 超过硬阈值 → 夹持（硬物）
 *              - Pn 超过学习基准 × 绝对比值 → 夹持（起步即夹）
 *          屏蔽：起动 CFG_AP_BLANK_MS（SR-AP-005）、全关软挡点以上 CFG_AP_MASK_CNT 区间（SR-AP-007）、
 *                电压阶跃后冻结积分（SR-AP-006）。
 *          学习基准（ap_seed_us）：学习完成后为 0（绝对比值判定不生效），第一次完整一键全关时
 *          装载该次平均 Pn（SR-AP-011），之后每次完整关闭按 1/8 更新。
 */
#ifndef ANTI_PINCH_H
#define ANTI_PINCH_H

#include "sunroof_context.h"

/**
 * @brief         初始化防夹模块（清判定状态与统计）。
 * @param[in,out] sys  全局上下文；写 sys->ap
 */
void AP_Init(SunroofSystem_t *sys);

/**
 * @brief         关闭方向运动开始时调用（仅已学习且位置可信时由 motion_ctrl 调用，SR-AP-010）。
 * @param[in,out] sys  全局上下文
 */
void AP_Start(SunroofSystem_t *sys);

/**
 * @brief         停止判定。
 * @param[in,out] sys  全局上下文
 */
void AP_Stop(SunroofSystem_t *sys);

/**
 * @brief         周期任务：统计 Pn、做夹持判定，结果写 sys->ap。
 * @param[in,out] sys  全局上下文
 */
void AP_Task(SunroofSystem_t *sys);

/**
 * @brief   学习统计开始：清累加器，之后开启方向的 Pn 样本计入统计。
 */
void AP_LearnBegin(void);

/**
 * @brief   学习统计结束。
 * @return  学习基准（Pn 平均值，饱和到 0xFFFF）；无样本返回 0
 */
u16  AP_LearnEnd(void);

/**
 * @brief         一次完整关闭（到全关软挡点、未触发防夹）后调用：用本次平均 Pn 更新学习基准。
 * @param[in,out] sys  全局上下文；写 sys->learn.ap_seed_us
 */
void AP_OnCloseComplete(SunroofSystem_t *sys);

#endif /* ANTI_PINCH_H */