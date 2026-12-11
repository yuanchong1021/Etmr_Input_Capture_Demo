/**
 * @file    sunroof_context.c
 * @brief   上下文初始化（实例 g_sys 在 main.c / 测试工程内定义为 static）
 *
 * @details 只负责把全局上下文结构置为确定的上电初值，不访问任何硬件。
 *          各模块的 Init 函数随后还会对自己负责的字段再做一次初始化。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "sunroof_context.h"
#include <string.h>

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief      清零全局上下文并设置安全初值。
 * @details    先整体清零，再对"0 值不等于安全初值"或需要显式说明的字段赋值：
 *             - 电压状态置 VOLT_INVALID，首次采样完成前禁止运动；
 *             - 电机请求 / 实际方向均为停止，状态机为 IDLE；
 *             - 学习状态为未学习，区间未知；
 *             - Hall 计数视为已稳定（上电未运动）。
 * @param[in,out] sys  全局上下文指针，不可为 NULL
 * @note       上电最先调用（由 SYS_MGR_Init 调用）。
 */
void Context_Init(SunroofSystem_t *sys)
{
    /* 整体清零：所有 bool = false，数值 = 0 */
    (void)memset(sys, 0, sizeof(*sys));

    /* 电源：初始化态，电压无效 */
    sys->power.mode       = PWR_INIT;
    sys->power.volt_state = VOLT_INVALID;   /* 首次采样前视为无效，禁止运动 */
    sys->power.volt_ok    = false;
    /* 电机：停止 */
    sys->motor.request    = DIR_STOP;
    sys->motor.actual     = DIR_STOP;
    sys->motor.last_dir   = DIR_STOP;
    sys->motor.fsm        = MFSM_IDLE;
    /* 学习：未学习，区间未知 */
    sys->learn.status     = LRN_UNLEARNED;
    sys->learn.zone       = ZONE_UNKNOWN;
    /* 运动管理：空闲 */
    sys->motion.mode      = MOT_IDLE;
    sys->motion.dir       = DIR_STOP;
    /* Hall：上电未运动，计数视为稳定 */
    sys->hall.settled     = true;
}
