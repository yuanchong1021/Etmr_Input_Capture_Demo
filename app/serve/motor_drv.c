/**
 * @file    motor_drv.c
 * @brief   服务层：MPQ6528 控制实现
 *
 * @details 驱动芯片内部状态机（1ms 快任务推进）：
 *
 *            [SLEEP] ─Wake─► [WAKING] ─≥4ms 且 nFAULT 高─► [READY]
 *                                                             │ nFAULT 低 ≥3ms
 *                                                             ▼
 *            [LOCKED] ◄─重试超限─ [FAULT_WAIT] ◄──────────── 立即高阻，fault = 1
 *                                    │ 1s 后
 *                                    ▼
 *                                [RESET_LOW] nSLEEP=0 2ms ─► [WAKING]（retry_cnt++）
 *
 *          LOCKED 只有下次 IGN 循环（休眠→软复位）才解除（SR-FLT-002）。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "motor_drv.h"
#include "hal_gpio.h"
#include "hal_pwm.h"
#include "hal_tick.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 类型定义                                                                    */
/* ========================================================================== */
/* 驱动芯片内部状态 */
typedef enum {
    DST_SLEEP = 0,      /* 休眠：nSLEEP = 0 */
    DST_WAKING,         /* 唤醒等待：nSLEEP = 1，等待 ≥ CFG_DRV_WAKE_MS 且 nFAULT 稳定为高 */
    DST_READY,          /* 就绪：可驱动，监视 nFAULT */
    DST_FAULT_WAIT,     /* 故障：桥臂高阻，等待重试间隔 */
    DST_RESET_LOW,      /* 故障复位：nSLEEP 拉低保持 CFG_FAULT_SLEEP_PULSE_MS */
    DST_LOCKED          /* 锁定：重试超限，保持关断到下次 IGN 循环 */
} drv_st_t;

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static drv_st_t s_st;           /* 当前内部状态 */
static u32      s_t_st;         /* 进入当前状态的时刻 */
static u8       s_nflt_cnt;     /* nFAULT 低电平连续计数（ms） */
static u8       s_ok_cnt;       /* 唤醒后 nFAULT 高电平连续计数（ms） */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      切换内部状态并记录进入时刻。
 * @param[in]  st  目标状态
 */
static void enter(drv_st_t st)
{
    s_st   = st;
    s_t_st = HAL_TICK_GetMs();
}

/**
 * @brief   读 nFAULT 是否有效（故障）。
 * @return  true = nFAULT 为低（芯片报故障）
 */
static bool nfault_active(void)
{
    return !HAL_GPIO_Read(HPIN_DRV_NFAULT);     /* 开漏低有效 */
}

/**
 * @brief         桥臂置高阻（滑行）。
 * @details       ENA / ENB 拉低，两路 PWM 占空比清零，记录占空比为 0。
 * @param[in,out] sys  全局上下文
 */
static void bridge_coast(SunroofSystem_t *sys)
{
    HAL_GPIO_Write(HPIN_DRV_ENA, false);
    HAL_GPIO_Write(HPIN_DRV_ENB, false);
    HAL_PWM_SetDuty(HAL_PWM_A, 0U);
    HAL_PWM_SetDuty(HAL_PWM_B, 0U);
    sys->drv.duty_pm = 0U;
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化驱动模块，功率级置安全态。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_DRV_Init(SunroofSystem_t *sys)
{
    HAL_PWM_Init();
    HAL_GPIO_Write(HPIN_DRV_NSLEEP, false);     /* 驱动芯片保持休眠 */
    bridge_coast(sys);
    s_nflt_cnt = 0U;
    s_ok_cnt   = 0U;
    sys->drv.awake     = false;
    sys->drv.ready     = false;
    sys->drv.fault     = false;
    sys->drv.locked    = false;
    sys->drv.retry_cnt = 0U;
    enter(DST_SLEEP);
}

/**
 * @brief         唤醒驱动芯片。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_DRV_Wake(SunroofSystem_t *sys)
{
    /* 只有休眠态可唤醒；锁定后本 IGN 循环内不再唤醒 */
    if ((s_st != DST_SLEEP) || sys->drv.locked)
    {
        return;
    }
    HAL_PWM_Init();                             /* 确保 PWM 计数器运行（Sleep 时已停止） */
    bridge_coast(sys);
    HAL_GPIO_Write(HPIN_DRV_NSLEEP, true);
    sys->drv.awake = true;
    sys->drv.ready = false;                     /* 等待唤醒时间满后由快任务置 ready */
    s_ok_cnt = 0U;
    enter(DST_WAKING);
}

/**
 * @brief         驱动芯片进入休眠。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_DRV_Sleep(SunroofSystem_t *sys)
{
    bridge_coast(sys);                          /* 先关 ENA / ENB */
    HAL_GPIO_Write(HPIN_DRV_NSLEEP, false);
    HAL_PWM_Stop();                             /* PWM 计数器停止，输出保持低 */
    sys->drv.awake = false;
    sys->drv.ready = false;
    /* 锁定状态不覆盖，保证锁定持续到软复位 */
    if (s_st != DST_LOCKED)
    {
        enter(DST_SLEEP);
    }
}

/**
 * @brief         下发桥臂输出。
 * @param[in,out] sys      全局上下文
 * @param[in]     out      输出模式
 * @param[in]     duty_pm  占空比（千分比），超过 CFG_MOTOR_DUTY_MAX_PM 时限幅
 * @retval        RET_OK     成功
 * @retval        RET_STATE  驱动未就绪或故障
 */
ret_t MOTOR_DRV_SetOutput(SunroofSystem_t *sys, drv_out_t out, u16 duty_pm)
{
    bool en = true;     /* 是否使能半桥（COAST 时为 false） */
    u16  da = 0U;       /* PWMA 占空比 */
    u16  db = 0U;       /* PWMB 占空比 */

    /* 非就绪或故障：强制高阻；请求本身就是高阻则视为成功 */
    if ((s_st != DST_READY) || sys->drv.fault)
    {
        bridge_coast(sys);
        return (out == DRV_OUT_COAST) ? RET_OK : RET_STATE;
    }
    /* 占空比限幅 */
    if (duty_pm > CFG_MOTOR_DUTY_MAX_PM)
    {
        duty_pm = CFG_MOTOR_DUTY_MAX_PM;
    }

    /* 根据输出模式计算两相占空比（PWM 相 = duty，另一相 = 0 即下管导通） */
    switch (out)
    {
        case DRV_OUT_OPEN:
#if (CFG_MOTOR_OPEN_IS_A_PWM != 0)
            da = duty_pm;  db = 0U;
#else
            da = 0U;       db = duty_pm;
#endif
            break;
        case DRV_OUT_CLOSE:
#if (CFG_MOTOR_OPEN_IS_A_PWM != 0)
            da = 0U;       db = duty_pm;
#else
            da = duty_pm;  db = 0U;
#endif
            break;
        case DRV_OUT_BRAKE:
#if (CFG_MOTOR_BRAKE_EN != 0U)
            da = 0U;       db = 0U;             /* 两下管导通 */
#else
            en = false;                         /* 刹车已屏蔽：按高阻滑行处理 */
#endif
            break;
        case DRV_OUT_COAST:
        default:
            en = false;
            break;
    }

    if (!en)
    {
        bridge_coast(sys);
        return RET_OK;
    }
    /* 先写 PWM 再使能，避免使能瞬间输出旧占空比 */
    HAL_PWM_SetDuty(HAL_PWM_A, da);
    HAL_PWM_SetDuty(HAL_PWM_B, db);
    HAL_GPIO_Write(HPIN_DRV_ENA, true);
    HAL_GPIO_Write(HPIN_DRV_ENB, true);
    /* 记录实际有效占空比（供防夹归一化使用） */
    sys->drv.duty_pm = (da > db) ? da : db;
    return RET_OK;
}

/**
 * @brief         驱动芯片状态机快任务（1 ms）。
 * @details       推进唤醒等待、nFAULT 滤波、故障等待 / 复位重试 / 锁定。
 * @param[in,out] sys  全局上下文
 */
void MOTOR_DRV_FastTask(SunroofSystem_t *sys)
{
    bool flt = nfault_active();     /* 本次 nFAULT 采样 */

    switch (s_st)
    {
        /* ---------------- 唤醒等待 ---------------- */
        case DST_WAKING:
            /* nFAULT 高电平连续计数，出现低电平则清零 */
            s_ok_cnt = flt ? 0U : (u8)(s_ok_cnt + 1U);
            if ((HAL_TICK_ElapsedMs(s_t_st) >= CFG_DRV_WAKE_MS) &&
                (s_ok_cnt >= CFG_NFAULT_FILTER_MS))
            {
                /* 唤醒时间满且 nFAULT 稳定为高：就绪 */
                sys->drv.ready = true;
                sys->drv.fault = false;
                s_nflt_cnt = 0U;
                enter(DST_READY);
            }
            else if (HAL_TICK_ElapsedMs(s_t_st) >= (CFG_DRV_WAKE_MS + 20U))
            {
                /* 唤醒后 nFAULT 一直为低：按故障处理 */
                bridge_coast(sys);
                sys->drv.fault = true;
                sys->drv.ready = false;
                enter(DST_FAULT_WAIT);
            }
            else { /* 等待 */ }
            break;

        /* ---------------- 就绪：监视 nFAULT ---------------- */
        case DST_READY:
            if (flt)
            {
                if (++s_nflt_cnt >= CFG_NFAULT_FILTER_MS)
                {
                    /* SR-FLT-001：立即关断输出，记录故障 */
                    bridge_coast(sys);
                    sys->drv.fault = true;
                    sys->drv.ready = false;
                    enter(DST_FAULT_WAIT);
                }
            }
            else
            {
                s_nflt_cnt = 0U;
            }
            break;

        /* ---------------- 故障等待：到时间后重试或锁定 ---------------- */
        case DST_FAULT_WAIT:
            if (HAL_TICK_ElapsedMs(s_t_st) >= CFG_FAULT_RETRY_MS)
            {
                if (sys->drv.retry_cnt >= CFG_FAULT_RETRY_MAX)
                {
                    /* SR-FLT-002：超过重试次数，锁定到下次 IGN 循环 */
                    sys->drv.locked = true;
                    HAL_GPIO_Write(HPIN_DRV_NSLEEP, false);
                    sys->drv.awake = false;
                    enter(DST_LOCKED);
                }
                else
                {
                    sys->drv.retry_cnt++;
                    HAL_GPIO_Write(HPIN_DRV_NSLEEP, false);    /* nSLEEP 低→高 复位 */
                    sys->drv.awake = false;
                    enter(DST_RESET_LOW);
                }
            }
            break;

        /* ---------------- 复位脉冲：nSLEEP 低电平保持后重新唤醒 ---------------- */
        case DST_RESET_LOW:
            if (HAL_TICK_ElapsedMs(s_t_st) >= CFG_FAULT_SLEEP_PULSE_MS)
            {
                HAL_GPIO_Write(HPIN_DRV_NSLEEP, true);
                sys->drv.awake = true;
                s_ok_cnt = 0U;
                enter(DST_WAKING);
            }
            break;

        /* ---------------- 锁定：持续保持高阻 ---------------- */
        case DST_LOCKED:
            bridge_coast(sys);
            break;

        /* ---------------- 休眠：无动作 ---------------- */
        case DST_SLEEP:
        default:
            break;
    }
}