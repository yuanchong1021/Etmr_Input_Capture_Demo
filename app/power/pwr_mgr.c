/**
 * @file    pwr_mgr.c
 * @brief   应用层：电源 / 休眠唤醒状态机实现
 *
 * @details 进入休眠的前提（SR-PWR-106）：电机已停止（含刹车结束）、Hall 计数稳定、NVM 已保存。
 *          IGN-OFF 后的运动由 motion_ctrl 处理：ACTIVE → PRE_SLEEP 时自动关闭天窗
 *          （CFG_IGNOFF_AUTO_CLOSE），关闭结束或不需要关闭时停机；本模块只等运动空闲后休眠。
 *          IGN-OFF 后先等待 CFG_IGNOFF_CLOSE_DELAY_MS 再关闭：等待期间 motion.ignoff_wait = true，
 *          本模块不休眠，等延时结束、关闭完成（或条件不满足取消等待）后才休眠。
 *          任务顺序保证：本任务在 MOTION_CTRL_Task 之前执行，进入 PRE_SLEEP 的同一周期
 *          motion_ctrl 已置 ignoff_wait（需要自动关闭时），下一周期不会误判休眠。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "pwr_mgr.h"
#include "motor_drv.h"
#include "hall_sensor.h"
#include "vbat_sense.h"
#include "pos_learn.h"
#include "hal_pwr.h"
#include "hal_tick.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 宏定义                                                                      */
/* ========================================================================== */
#define PRE_SLEEP_SETTLE_MAX_MS     (2000U)     /* 等待计数稳定的上限（防 Hall 抖动卡住休眠） */

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static u32 s_t_state;           /* 进入当前电源模式的时刻（ms） */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief         切换电源模式并记录进入时刻。
 * @details       进入 PWR_PRE_SLEEP 时同时记录 IGN-OFF 时刻，供 motion_ctrl
 *                判断 IGN-OFF 自动关闭的运行上限（CFG_IGNOFF_CLOSE_MAX_MS）。
 * @param[in,out] sys  全局上下文
 * @param[in]     m    目标电源模式
 */
static void enter(SunroofSystem_t *sys, power_mode_t m)
{
    sys->power.mode = m;
    s_t_state = HAL_TICK_GetMs();
    if (m == PWR_PRE_SLEEP)
    {
        sys->power.t_ign_off_ms = s_t_state;
    }
}

/**
 * @brief      判断电机是否已完全静止、可以休眠。
 * @details    需同时满足：电机未运行、电机状态机处于 IDLE 或 FAULT（刹车已结束）、
 *             运动管理处于空闲。
 * @param[in]  sys  全局上下文（只读）
 * @return     true = 电机已静止
 */
static bool motor_quiet(const SunroofSystem_t *sys)
{
    return !sys->motor.running &&
           ((sys->motor.fsm == MFSM_IDLE) || (sys->motor.fsm == MFSM_FAULT)) &&
           (sys->motion.mode == MOT_IDLE);
}

/**
 * @brief         执行休眠流程（不返回）。
 * @details       保存位置 → 驱动芯片休眠 → 关闭 Hall 捕获与 ADC → 置模式 → MCU 休眠。
 *                IGN-ON 唤醒后由 HAL_PWR_EnterSleep 执行软复位。
 * @param[in,out] sys  全局上下文
 */
static void go_sleep(SunroofSystem_t *sys)
{
    POS_LEARN_SaveNow(sys);                     /* SR-PWR-102：保存位置等数据 */
    MOTOR_DRV_Sleep(sys);                       /* 先关 EN，再 nSLEEP = 0 */
    HALL_SENSOR_Deinit();
    VBAT_SENSE_Deinit();
    sys->power.mode = PWR_SLEEP;
    HAL_PWR_EnterSleep();                       /* 不返回：IGN-ON 唤醒后软复位 */
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化电源状态机。
 * @param[in,out] sys  全局上下文
 */
void PWR_MGR_Init(SunroofSystem_t *sys)
{
    enter(sys, PWR_INIT);
}

/**
 * @brief         电源状态机周期任务。
 * @param[in,out] sys  全局上下文
 */
void PWR_MGR_Task(SunroofSystem_t *sys)
{
    bool ign = sys->power.ign_on;       /* 滤波后的 IGN 状态 */

    switch (sys->power.mode)
    {
        /* ---------------- 上电初始化：等待 IGN 滤波结果建立 ---------------- */
        case PWR_INIT:
            if (sys->system.init_done && sys->power.ign_valid)
            {
                if (ign)
                {
                    MOTOR_DRV_Wake(sys);        /* SR-PWR-101：nSLEEP 拉高，≥3ms 后允许运动 */
                    enter(sys, PWR_WAKEUP);
                }
                else
                {
                    enter(sys, PWR_PRE_SLEEP);  /* 常电上电但 IGN-OFF：直接休眠 */
                }
            }
            break;

        /* ---------------- 唤醒中：等待 MPQ6528 就绪 ---------------- */
        case PWR_WAKEUP:
            if (!ign)
            {
                enter(sys, PWR_PRE_SLEEP);
            }
            else if (sys->drv.ready || sys->drv.fault || sys->drv.locked)
            {
                enter(sys, PWR_ACTIVE);         /* 驱动故障时也进入 ACTIVE，由 motion_ctrl 禁止运动 */
            }
            else { /* 等待唤醒 */ }
            break;

        /* ---------------- 正常工作：监视 IGN-OFF ---------------- */
        case PWR_ACTIVE:
            if (!ign)
            {
                enter(sys, PWR_PRE_SLEEP);      /* SR-PWR-102 / 103：motion_ctrl 据此停机 */
            }
            break;

        /* ---------------- 休眠准备：等电机停止、计数稳定 ---------------- */
        case PWR_PRE_SLEEP:
            if (ign)
            {
                /* 休眠前 IGN 恢复：回到工作（不自动恢复之前的运动） */
                if (sys->drv.awake)
                {
                    enter(sys, PWR_ACTIVE);
                }
                else
                {
                    MOTOR_DRV_Wake(sys);
                    enter(sys, PWR_WAKEUP);
                }
            }
            else if (!sys->motion.ignoff_wait &&        /* IGN-OFF 延时等待自动关闭期间不休眠 */
                     motor_quiet(sys) &&
                     (sys->hall.settled || (HAL_TICK_ElapsedMs(s_t_state) >= PRE_SLEEP_SETTLE_MAX_MS)))
            {
                /* 电机静止且计数稳定（或等待超时）：执行休眠，不返回 */
                go_sleep(sys);
            }
            else { /* 等待电机停止 / 计数稳定 */ }
            break;

        /* ---------------- 休眠（实际不会在此停留） ---------------- */
        case PWR_SLEEP:
        default:
            break;
    }
}