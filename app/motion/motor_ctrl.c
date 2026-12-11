/**
 * @file    motor_ctrl.c
 * @brief   应用层：电机状态机实现
 *
 * @details SR-MOT-003：软起（占空比斜坡）+ 停止刹车（两下管导通 CFG_MOTOR_BRAKE_MS 后高阻）
 *          SR-MOT-004：换向前停止并等待 T_Rev（从停机时刻算起，包括防夹反转）
 *          SR-MOT-005：占空比 = Veff_target / Vbat，18~36V 下等效电压一致
 *          SR-FLT-005：单次运行超过 max_runtime_ms 强制停止
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "motor_ctrl.h"
#include "motor_drv.h"
#include "hall_sensor.h"
#include "hal_tick.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static u32 s_t_state;           /* 进入当前状态的时刻（刹车保持计时用） */
static u32 s_t_run_start;       /* 本次起转时刻（软起斜坡与运行时长计时用） */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief         切换电机状态并记录进入时刻。
 * @param[in,out] sys  全局上下文
 * @param[in]     st   目标状态
 */
static void enter(SunroofSystem_t *sys, motor_fsm_t st)
{
    sys->motor.fsm = st;
    s_t_state = HAL_TICK_GetMs();
}

/* ========================================================================== */
/* 对外接口（占空比）                                                          */
/* ========================================================================== */

/**
 * @brief      计算电压补偿后的目标占空比。
 * @param[in]  sys  全局上下文
 * @return     目标占空比（千分比）
 */
u16 MOTOR_CTRL_TargetDuty(const SunroofSystem_t *sys)
{
#if (CFG_MOTOR_VCOMP_EN != 0U)
    u32 d;      /* 计算得到的占空比 */
    /* 电压未知：取上限（此时 volt_ok 为 false，实际不会运行） */
    if (sys->power.vbat_mv == 0U)
    {
        return CFG_MOTOR_DUTY_MAX_PM;
    }
    /* duty(‰) = Veff_target × 1000 / Vbat */
    d = ((u32)CFG_MOTOR_VEFF_TARGET_MV * 1000U) / sys->power.vbat_mv;
    return (d > CFG_MOTOR_DUTY_MAX_PM) ? (u16)CFG_MOTOR_DUTY_MAX_PM : (u16)d;
#else
    (void)sys;
    return CFG_MOTOR_DUTY_FIXED_PM;
#endif
}

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      计算软起斜坡当前占空比。
 * @details    从 d0 = min(初始占空比, 目标) 起，在 CFG_MOTOR_SOFTSTART_MS 内线性升至目标；
 *             斜坡结束后直接返回目标值（目标值随电压实时变化）。
 * @param[in]  sys  全局上下文
 * @return     当前应下发的占空比（千分比）
 */
static u16 ramp_duty(const SunroofSystem_t *sys)
{
    u16 tgt = MOTOR_CTRL_TargetDuty(sys);           /* 目标占空比 */
    u32 t   = HAL_TICK_ElapsedMs(s_t_run_start);    /* 起转后经过时间 */
    u16 d0  = (CFG_MOTOR_SOFTSTART_INIT_PM < tgt) ? (u16)CFG_MOTOR_SOFTSTART_INIT_PM : tgt; /* 斜坡起点 */

    if (t >= CFG_MOTOR_SOFTSTART_MS)
    {
        return tgt;
    }
    /* 线性插值：d0 + (tgt − d0) × t / T_soft */
    return (u16)(d0 + (((u32)(tgt - d0) * t) / CFG_MOTOR_SOFTSTART_MS));
}

/**
 * @brief      运动方向 → 桥臂输出模式。
 * @param[in]  d  运动方向
 * @return     DRV_OUT_OPEN / DRV_OUT_CLOSE / DRV_OUT_COAST
 */
static drv_out_t dir_to_out(motion_dir_t d)
{
    return (d == DIR_OPEN) ? DRV_OUT_OPEN : ((d == DIR_CLOSE) ? DRV_OUT_CLOSE : DRV_OUT_COAST);
}

/**
 * @brief         标记电机已停止。
 * @details       实际方向清为停止、running = false，记录停机原因与时刻（换向等待起点），
 *                运行时长清零。不操作桥臂输出。
 * @param[in,out] sys     全局上下文
 * @param[in]     reason  停机原因
 */
static void mark_stopped(SunroofSystem_t *sys, stop_reason_t reason)
{
    sys->motor.actual      = DIR_STOP;
    sys->motor.running     = false;
    sys->motor.stop_reason = reason;
    sys->motor.t_stop_ms   = HAL_TICK_GetMs();
    sys->motor.runtime_ms  = 0U;
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化电机状态机。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_CTRL_Init(SunroofSystem_t *sys)
{
    sys->motor.request        = DIR_STOP;
    sys->motor.last_dir       = DIR_STOP;
    sys->motor.max_runtime_ms = CFG_RUN_MAX_UNLEARNED_MS;
    mark_stopped(sys, STOPR_NONE);
    /* 停机时刻前移 T_Rev，使上电后首次起动无需等待换向时间 */
    sys->motor.t_stop_ms      = HAL_TICK_GetMs() - CFG_MOTOR_REV_WAIT_MS;
    (void)MOTOR_DRV_SetOutput(sys, DRV_OUT_COAST, 0U);
    enter(sys, MFSM_IDLE);
}

/**
 * @brief         刹车停机。
 * @param[in,out] sys     全局上下文
 * @param[in]     reason  停机原因
 */
void MOTOR_CTRL_Stop(SunroofSystem_t *sys, stop_reason_t reason)
{
    sys->motor.request = DIR_STOP;
    /* 故障态桥臂已由驱动层关断，不再下发刹车 */
    if (sys->motor.fsm == MFSM_FAULT)
    {
        return;
    }
    /* 仅运行中才需要刹车 */
    if ((sys->motor.fsm == MFSM_STARTING) || (sys->motor.fsm == MFSM_RUNNING))
    {
        (void)MOTOR_DRV_SetOutput(sys, DRV_OUT_BRAKE, 0U);
        mark_stopped(sys, reason);
        enter(sys, MFSM_BRAKING);
    }
}

/**
 * @brief         电机状态机周期任务。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_CTRL_Task(SunroofSystem_t *sys)
{
    motion_dir_t req = sys->motor.request;  /* 本周期请求方向 */

    /* 驱动故障优先：任意状态进入 FAULT（motor_drv 已关断输出） */
    if (sys->drv.fault || sys->drv.locked)
    {
        if (sys->motor.fsm != MFSM_FAULT)
        {
            if (sys->motor.running)
            {
                mark_stopped(sys, STOPR_DRVFAULT);
            }
            sys->motor.request = DIR_STOP;
            enter(sys, MFSM_FAULT);
        }
        return;
    }

    switch (sys->motor.fsm)
    {
        /* ---------------- 停止：等待起动请求 ---------------- */
        case MFSM_IDLE:
            if ((req != DIR_STOP) && sys->drv.ready)
            {
                /* 换向等待（SR-MOT-004）：反向启动需距上次停机 ≥ T_Rev */
                bool rev_ok = (req == sys->motor.last_dir) ||
                              (HAL_TICK_ElapsedMs(sys->motor.t_stop_ms) >= CFG_MOTOR_REV_WAIT_MS);
                if (rev_ok)
                {
                    /* 通知 Hall 模块复位本次运行统计，再下发软起初始占空比 */
                    HALL_SENSOR_OnMotorStart(sys, req);
                    s_t_run_start = HAL_TICK_GetMs();
                    if (MOTOR_DRV_SetOutput(sys, dir_to_out(req), ramp_duty(sys)) == RET_OK)
                    {
                        sys->motor.actual      = req;
                        sys->motor.last_dir    = req;
                        sys->motor.running     = true;
                        sys->motor.runtime_ms  = 0U;
                        sys->motor.stop_reason = STOPR_NONE;
                        enter(sys, MFSM_STARTING);
                    }
                }
            }
            break;

        /* ---------------- 软起 / 运行 ---------------- */
        case MFSM_STARTING:
        case MFSM_RUNNING:
            sys->motor.runtime_ms = HAL_TICK_ElapsedMs(s_t_run_start);
            if (req != sys->motor.actual)
            {
                MOTOR_CTRL_Stop(sys, STOPR_REQUEST);            /* 停止或换向：先刹车 */
            }
            else if (sys->motor.runtime_ms >= sys->motor.max_runtime_ms)
            {
                MOTOR_CTRL_Stop(sys, STOPR_TIMEOUT);            /* SR-FLT-005 */
            }
            else
            {
                /* 持续刷新占空比（软起斜坡 / 电压补偿） */
                (void)MOTOR_DRV_SetOutput(sys, dir_to_out(sys->motor.actual), ramp_duty(sys));
                if ((sys->motor.fsm == MFSM_STARTING) &&
                    (sys->motor.runtime_ms >= CFG_MOTOR_SOFTSTART_MS))
                {
                    enter(sys, MFSM_RUNNING);
                }
            }
            break;

        /* ---------------- 刹车保持 ---------------- */
        case MFSM_BRAKING:
            if (HAL_TICK_ElapsedMs(s_t_state) >= CFG_MOTOR_BRAKE_MS)
            {
                /* 刹车时间满：桥臂高阻 */
                (void)MOTOR_DRV_SetOutput(sys, DRV_OUT_COAST, 0U);
                enter(sys, MFSM_IDLE);
            }
            break;

        /* ---------------- 驱动故障 ---------------- */
        case MFSM_FAULT:
        default:
            /* 驱动已恢复（走到这里说明 fault/locked 均已清除） */
            if (sys->drv.ready)
            {
                (void)MOTOR_DRV_SetOutput(sys, DRV_OUT_COAST, 0U);
                enter(sys, MFSM_IDLE);
            }
            break;
    }
}
