/**
 * @file    pos_learn.h
 * @brief   应用层：行程学习、软挡点、位置保持与 NVM 存取（SR-LRN-xxx）
 *
 * @details 学习状态：
 *            UNLEARNED ──关闭堵转（全关机械挡点 = 原点）──► LEARNED（写 NVM）
 *                ▲                                            │
 *                └──── 全关长按 B 7s（重新学习，清除行程与防夹参数）◄──┘
 *            POS_UNTRUSTED（异常复位 / Hall 故障）──关闭堵转（机械挡点）──► LEARNED（原点校正）
 *
 *          只撞全关机械挡点确定原点，不撞全开机械挡点。起翘位置、全开位置、全行程用时
 *          均为宏标定（CFG_POS_N_TILT / CFG_POS_N_OPEN / CFG_POS_T_FULL_MS，见 cfg_sunroof.h）。
 */
#ifndef POS_LEARN_H
#define POS_LEARN_H

#include "sunroof_context.h"

/** 堵转事件处理结果 */
typedef enum {
    LEVT_NONE = 0,          /**< 无学习相关事件 */
    LEVT_LEARN_OK,          /**< 关闭堵转找到原点，学习完成（已写 NVM） */
    LEVT_ORIGIN_RESTORED,   /**< 位置不可信 → 关闭到机械挡点后恢复已学习 */
    LEVT_ORIGIN_CORRECTED   /**< 已学习状态在全关附近堵转，校正原点（SR-LRN-304） */
} learn_evt_t;

/**
 * @brief         初始化：读 NVM 恢复学习参数与位置，并初始化 hall_sensor。
 * @param[in,out] sys  全局上下文；写 sys->learn、sys->fault.nvm
 */
void        POS_LEARN_Init(SunroofSystem_t *sys);

/**
 * @brief         周期任务：区间计算、停止稳定后保存位置、惯性超程自学习。
 * @param[in,out] sys  全局上下文
 */
void        POS_LEARN_Task(SunroofSystem_t *sys);

/**
 * @brief      已学习且位置可信（可用一键到位 / 软挡点 / 防夹）。
 * @param[in]  sys  全局上下文
 * @return     true = 可信
 */
bool        POS_LEARN_IsTrusted(const SunroofSystem_t *sys);

/**
 * @brief      学习流程进行中（重新学习已触发、尚未撞到全关机械挡点）。
 * @param[in]  sys  全局上下文
 * @return     true = 学习进行中
 */
bool        POS_LEARN_InProgress(const SunroofSystem_t *sys);

/**
 * @brief         运动开始前调用：已学习时先写"运动中"标记（位置不可信），掉电/复位后据此判定。
 * @param[in,out] sys  全局上下文
 */
void        POS_LEARN_OnMotionStart(SunroofSystem_t *sys);

/**
 * @brief         到位停止时调用（target = 目标位置）：停稳后按到位偏差修正提前量。
 * @param[in,out] sys     全局上下文
 * @param[in]     target  本次到位的目标位置
 */
void        POS_LEARN_OnTargetStop(SunroofSystem_t *sys, s32 target);

/**
 * @brief         堵转事件（由 motion_ctrl 在停机前调用）。
 * @param[in,out] sys  全局上下文
 * @param[in]     dir  堵转时的运动方向
 * @return        学习事件，见 learn_evt_t
 */
learn_evt_t POS_LEARN_OnStall(SunroofSystem_t *sys, motion_dir_t dir);

/**
 * @brief         学习中止（电压异常 / nFAULT / IGN-OFF，SR-LRN-105 / SR-PWR-004）：保持未学习，不写 NVM。
 * @param[in,out] sys  全局上下文
 */
void        POS_LEARN_Abort(SunroofSystem_t *sys);

/**
 * @brief         触发重新学习（SR-LRN-201~204）：清除行程与防夹参数并写 NVM。
 * @param[in,out] sys  全局上下文
 */
void        POS_LEARN_StartRelearn(SunroofSystem_t *sys);

/**
 * @brief         位置不可信（Hall 故障）。
 * @param[in,out] sys  全局上下文
 */
void        POS_LEARN_SetUntrusted(SunroofSystem_t *sys);

/**
 * @brief         休眠前立即保存（SR-PWR-102 / SR-PWR-106）。
 * @param[in,out] sys  全局上下文
 */
void        POS_LEARN_SaveNow(SunroofSystem_t *sys);

/**
 * @brief      本次运行超时上限（SR-FLT-005）。
 * @param[in]  sys  全局上下文
 * @return     超时上限（ms）
 */
u32         POS_LEARN_MaxRuntime(const SunroofSystem_t *sys);

/**
 * @brief      位置区间计算（供测试）。
 * @param[in]  sys  全局上下文
 * @param[in]  pos  位置（Hall 计数）
 * @return     所在区间；非 LRN_LEARNED 时返回 ZONE_UNKNOWN
 */
pos_zone_t  POS_LEARN_Zone(const SunroofSystem_t *sys, s32 pos);

#endif /* POS_LEARN_H */