/**
 * @file    motion_ctrl.c
 * @brief   应用层：运动管理实现
 *
 * @details 短按一键到位表（SR-KEY-101/102，仅已学习且位置可信）：
 *            当前区间        A 短按            B 短按
 *            全关            → 起翘            无动作
 *            全关~起翘       → 起翘            → 全关
 *            起翘            → 全开            → 全关
 *            起翘~全开       → 全开            → 全关（直达，途经起翘不停）
 *            全开            无动作            → 全关（直达）
 *
 *          按键锁 key_lock：防夹反转、按键停止自动运动、双键同按、堵转、禁止条件停机、
 *          点动到达软挡点等情况置位；两键全部松开后才解除（SR-KEY-005 / SR-AP-009 / SR-PWR-003）。
 *
 *          重新学习（SR-KEY-204 / SR-LRN-201）：无论是长按点动还是短按一键关闭，到达全关软挡点
 *          电机停止后，再次按下 B 并只按住 B 累计 7s，即冲破软挡点关到机械挡点重新学习。
 *            - 计时从"再次按下"的那一刻开始；点动关闭时一直按住 B 到达软挡点不算，须松开再按
 *              （到达软挡点停机会置按键锁，松开后才解锁）；
 *            - B 松开、按下 A、离开全关、电机运动、出现禁止条件时计时清零。
 *
 *          标定循环（重新学习的延伸）：
 *            - 7s 触发重新学习，关到机械挡点学习完成后，B 仍不松开、按下起累计满
 *              CFG_KEY_LEARN_CYCLE_MS（20s）→ 再次关闭撞全关机械挡点后停止（原点校正）；
 *            - 此后（B 已松开）点按 A：天窗自动运行到标定全开位置（l->soft_open = CFG_POS_N_OPEN），
 *              停留 CFG_CAL_OPEN_DWELL_MS 后自动运行到全关软挡点（带防夹，完成后更新防夹基准）；
 *            - 20s 内松开 B / 按下 A、等待期间按 B 或长按 A、运行中按任意键、堵转 / 故障 / 防夹 / IGN-OFF 等
 *              均结束标定循环，之后按普通逻辑处理。
 *
 *          IGN-OFF 自动关闭（SR-PWR-103，CFG_IGNOFF_AUTO_CLOSE）：电源由 ACTIVE 进入 PRE_SLEEP 时，
 *          若已学习且位置可信、不在全关：正在进行的一键全关接着关；其它运动先停止，
 *          等待 CFG_IGNOFF_CLOSE_DELAY_MS（4s，期间不休眠）后一键关闭到全关软挡点（带防夹）。
 *            - 等待期间 IGN 恢复 / 条件不再满足：取消，不关闭；
 *            - 关闭中按任意键停止、防夹反转到全开、堵转、超时（CFG_IGNOFF_CLOSE_MAX_MS，从开始关闭起算）后
 *              不再重试，直接休眠；
 *            - 未学习 / 位置不可信 / 重新学习中 / 电压或驱动异常：不关闭，停机休眠；
 *            - 关闭过程中 IGN 恢复：继续关闭（同普通一键全关，可按键停止）。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "motion_ctrl.h"
#include "motor_ctrl.h"
#include "pos_learn.h"
#include "anti_pinch.h"
#include "hal_tick.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static bool s_started;          /* 本次运动电机已经起转过 */
static u32  s_relearn_ms;       /* 重新学习计时（全关 + 只按住 B） */
static bool s_relearn_seen;     /* 本周期执行过重新学习判定（未执行则计时清零） */
static bool s_ignoff_close;     /* IGN-OFF 自动关闭进行中（含防夹反转），PRE_SLEEP 下允许运动 */
static bool s_ignoff_wait;      /* IGN-OFF 后延时等待自动关闭中 */
static power_mode_t s_prev_pwr; /* 上周期电源模式（检测 ACTIVE → PRE_SLEEP） */

/** 标定循环状态（重新学习 7s 之后的 20s 二次撞点 + 点按 A 全开再全关） */
typedef enum {
    CAL_IDLE = 0,               /* 无标定循环 */
    CAL_HOLD,                   /* 7s 学习已触发，B 仍按住，继续计时到 CFG_KEY_LEARN_CYCLE_MS */
    CAL_STRIKE2,                /* 20s 到：二次关闭撞机械挡点中 */
    CAL_WAIT_A,                 /* 二次撞点完成，等待点按 A */
    CAL_OPENING,                /* 自动运行到标定全开位置 */
    CAL_OPEN_DWELL,             /* 全开位置停留 */
    CAL_CLOSING                 /* 自动运行到全关 */
} cal_state_t;
static cal_state_t s_cal;       /* 标定循环状态 */
static u32  s_cal_ms;           /* CAL_HOLD：B 按住累计时间（含前 7s） */
static u32  s_cal_t0;           /* CAL_OPEN_DWELL：进入停留的时刻 */

/* ========================================================================== */
/* 内部函数：运动启停                                                          */
/* ========================================================================== */

/**
 * @brief         结束当前运动任务。
 * @details       电机运行中则刹车停机并记录原因，否则只清请求；停止防夹判定；
 *                运动模式回到空闲；lock 为 true 时置按键锁。
 * @param[in,out] sys     全局上下文
 * @param[in]     reason  停机原因
 * @param[in]     lock    是否置按键锁（需两键松开后才能再次操作）
 */
static void stop_motion(SunroofSystem_t *sys, stop_reason_t reason, bool lock)
{
    motion_state_t *m = &sys->motion;

    if (sys->motor.running)
    {
        MOTOR_CTRL_Stop(sys, reason);
    }
    else
    {
        sys->motor.request = DIR_STOP;
    }
    AP_Stop(sys);
    m->mode   = MOT_IDLE;
    m->dir    = DIR_STOP;
    s_started = false;
    if (lock)
    {
        m->key_lock = true;
    }
}

/**
 * @brief         启动一个运动任务。
 * @details       从空闲启动时先写 NVM"运动中"标记；设置模式 / 方向 / 目标，
 *                下发电机请求与本次超时上限；满足条件时启用防夹。
 * @param[in,out] sys     全局上下文
 * @param[in]     mode    运动模式
 * @param[in]     dir     运动方向
 * @param[in]     target  目标位置（仅 AUTO / AP_REVERSE 有意义，其它模式传 0 或软挡点）
 */
static void start_motion(SunroofSystem_t *sys, motion_mode_t mode, motion_dir_t dir, s32 target)
{
    motion_state_t *m = &sys->motion;

    if (m->mode == MOT_IDLE)
    {
        POS_LEARN_OnMotionStart(sys);           /* 写"运动中"标记（SR-LRN-303） */
    }
    m->mode   = mode;
    m->dir    = dir;
    m->target = target;
    s_started = false;
    sys->motor.request        = dir;
    sys->motor.max_runtime_ms = POS_LEARN_MaxRuntime(sys);

    AP_Stop(sys);
    /* 防夹：仅关闭方向、已学习且位置可信（SR-AP-001 / SR-AP-010） */
    if ((dir == DIR_CLOSE) && POS_LEARN_IsTrusted(sys) &&
        ((mode == MOT_AUTO) || ((mode == MOT_JOG) && (CFG_AP_IN_JOG != 0))))
    {
        AP_Start(sys);
    }
}

/**
 * @brief      判断当前是否禁止运动。
 * @details    检查顺序（优先级从高到低）：电源模式非 ACTIVE（可选：IGN-OFF 后允许完成自动动作）
 *             → 电压异常 → 驱动故障 / 锁定 → 热保护。
 * @param[in]  sys  全局上下文
 * @return     禁止原因；STOPR_NONE 表示允许运动
 */
static stop_reason_t inhibit_reason(const SunroofSystem_t *sys)
{
    if (sys->power.mode != PWR_ACTIVE)
    {
        /* SR-PWR-103：IGN-OFF 自动关闭（含防夹反转）进行中且未超时，允许运动 */
        if (!(s_ignoff_close && (sys->power.mode == PWR_PRE_SLEEP) &&
              ((sys->motion.mode == MOT_AUTO) || (sys->motion.mode == MOT_AP_REVERSE)) &&
              (HAL_TICK_ElapsedMs(sys->power.t_ign_off_ms) <
               (CFG_IGNOFF_CLOSE_DELAY_MS + CFG_IGNOFF_CLOSE_MAX_MS))))
        {
            return STOPR_POWER;
        }
    }
    if (!sys->power.volt_ok)                    { return STOPR_VOLTAGE;  }   /* SR-PWR-002 */
    if (sys->drv.fault || sys->drv.locked)      { return STOPR_DRVFAULT; }   /* SR-FLT-001/002 */
    if (sys->fault.thermal)                     { return STOPR_THERMAL;  }   /* SR-FLT-006 */
    return STOPR_NONE;
}

/* ========================================================================== */
/* 内部函数：运行监视                                                          */
/* ========================================================================== */

/**
 * @brief         堵转处理。
 * @details       - 位置可信：关闭方向在原点区以外堵转按防夹处理（SR-FLT-003），反转到全开；
 *                  其它情况（全关附近 / 开启方向）交给 pos_learn 做原点校正后停机；
 *                - 位置不可信 / 未学习 / 重新学习：堵转即学习事件，交给 pos_learn 处理后停机
 *                  （关闭方向撞全关机械挡点即学习完成，开启方向堵转只停机）。
 * @param[in,out] sys  全局上下文
 */
static void handle_stall(SunroofSystem_t *sys)
{
    motion_dir_t  d    = sys->motor.actual;     /* 堵转方向 */

    if (POS_LEARN_IsTrusted(sys))
    {
        if ((d == DIR_CLOSE) && (sys->hall.pos > CFG_POS_ORIGIN_ZONE))
        {
            /* SR-FLT-003：非端点关闭堵转 → 按防夹处理，反向开启到全开 */
            stop_motion(sys, STOPR_PINCH, true);
            start_motion(sys, MOT_AP_REVERSE, DIR_OPEN, sys->learn.soft_open);
            return;
        }
        (void)POS_LEARN_OnStall(sys, d);        /* 全关附近堵转：校正原点（SR-LRN-304） */
        stop_motion(sys, STOPR_STALL, true);
        return;
    }

    /* 未学习 / 位置不可信 / 重新学习：堵转即学习事件（关闭堵转 = 原点，学习完成） */
    (void)POS_LEARN_OnStall(sys, d);
    stop_motion(sys, STOPR_STALL, true);
}

/**
 * @brief         运动中监视（mode != MOT_IDLE 时调用）。
 * @details       按优先级依次处理：
 *                a) 电机已自行停止（超时 / 驱动故障）；
 *                b) 防夹触发 → 停止并反转到全开；
 *                c) 堵转；
 *                d) 运动中的按键：点动松键即停，自动运动中按任意键即停；
 *                e) 位置可信时的到位 / 软挡点判定（含惯性提前量）。
 * @param[in,out] sys  全局上下文
 */
static void supervise(SunroofSystem_t *sys)
{
    motion_state_t    *m  = &sys->motion;
    const key_state_t *ka = &sys->input.key[KEY_A];
    const key_state_t *kb = &sys->input.key[KEY_B];
    const learn_state_t *l = &sys->learn;
    s32  pos     = sys->hall.pos;                   /* 当前位置 */
    bool trusted = POS_LEARN_IsTrusted(sys);        /* 位置是否可信 */

    /* a) 电机已自行停止（运行超时 / 驱动故障） */
    if (s_started && !sys->motor.running)
    {
        stop_motion(sys, sys->motor.stop_reason, true);
        return;
    }

    /* b) 防夹触发（SR-AP-008）：停止 → T_Rev → 开启到全开；按键需松开后重新操作（SR-AP-009） */
    if (sys->ap.triggered)
    {
        sys->ap.triggered = false;
        stop_motion(sys, STOPR_PINCH, true);
        start_motion(sys, MOT_AP_REVERSE, DIR_OPEN, l->soft_open);
        return;
    }

    /* c) 堵转 */
    if (sys->hall.stalled && sys->motor.running)
    {
        handle_stall(sys);
        return;
    }

    /* d) 运动中的按键 */
    if (m->mode == MOT_JOG)
    {
        /* 点动：检查与运动方向对应的按键 */
        const key_state_t *k = (m->dir == DIR_OPEN) ? ka : kb;
        if (!k->pressed)
        {
            stop_motion(sys, STOPR_REQUEST, false);     /* SR-KEY-201/202 松开即停 */
            return;
        }
    }
    else if (!m->key_lock && (((ka->evt | kb->evt) & KEY_EVT_PRESS) != 0U))
    {
        /* SR-KEY-103/104：自动运动中按任意键立即停止，不自动反转 */
        stop_motion(sys, STOPR_REQUEST, true);
        return;
    }
    else { /* 无按键 */ }

    /* e) 到位 / 软挡点（已学习且位置可信），提前量 = 惯性超程估计（SR-LRN-153） */
    if (!trusted)
    {
        return;
    }
    if ((m->mode == MOT_AUTO) || (m->mode == MOT_AP_REVERSE))
    {
        if ((m->dir == DIR_OPEN) && (pos >= (m->target - (s32)l->ovr_open)))
        {
            /* 开启到位；标定循环中到达全开位置 → 停留后自动全关 */
            bool cal_open = (s_cal == CAL_OPENING) && (m->mode == MOT_AUTO);
            POS_LEARN_OnTargetStop(sys, m->target);
            stop_motion(sys, STOPR_REQUEST, false);
            if (cal_open)
            {
                s_cal    = CAL_OPEN_DWELL;
                s_cal_t0 = HAL_TICK_GetMs();
            }
        }
        else if ((m->dir == DIR_CLOSE) && (pos <= (m->target + (s32)l->ovr_close)))
        {
            /* 关闭到位；一键全关完成时更新防夹学习基准 */
            bool full_close = (m->target == l->soft_close) && (m->mode == MOT_AUTO);
            POS_LEARN_OnTargetStop(sys, m->target);
            stop_motion(sys, STOPR_REQUEST, false);
            if (full_close)
            {
                AP_OnCloseComplete(sys);
            }
        }
        else { /* 运行中 */ }
    }
    else if (m->mode == MOT_JOG)
    {
        /* SR-KEY-203：点动到达软挡点自动停止（按键仍按住也停），途经起翘不停 */
        if (((m->dir == DIR_OPEN)  && (pos >= (l->soft_open  - (s32)l->ovr_open))) ||
            ((m->dir == DIR_CLOSE) && (pos <= (l->soft_close + (s32)l->ovr_close))))
        {
            POS_LEARN_OnTargetStop(sys, (m->dir == DIR_OPEN) ? l->soft_open : l->soft_close);
            stop_motion(sys, STOPR_REQUEST, true);   /* 锁键：须松开再按才计重新学习 */
        }
    }
    else { /* 重新学习类模式无软挡点 */ }
}

/* ========================================================================== */
/* 内部函数：停止状态下的按键                                                  */
/* ========================================================================== */

/**
 * @brief         停止状态下的按键处理。
 * @details       按键锁定或电源非 ACTIVE 时不响应。
 *                - 位置可信：短按 A / B 按一键到位表运动；长按 A / B 点动（离软挡点有余量时）；
 *                - 未学习 / 位置不可信 / 重新学习中：单键按下即点动（SR-LRN-003 / SR-LRN-204）。
 * @param[in,out] sys  全局上下文
 */
static void handle_idle_keys(SunroofSystem_t *sys)
{
    const key_state_t *ka = &sys->input.key[KEY_A];
    const key_state_t *kb = &sys->input.key[KEY_B];
    const learn_state_t *l = &sys->learn;
    s32 pos = sys->hall.pos;    /* 当前位置 */

    if (sys->motion.key_lock || (sys->power.mode != PWR_ACTIVE))
    {
        return;
    }

    if (POS_LEARN_IsTrusted(sys))
    {
        pos_zone_t z = l->zone;     /* 当前区间 */

        if ((ka->evt & KEY_EVT_SHORT) != 0U)
        {
            /* A 短按：全关 / 全关~起翘 → 起翘；起翘 / 起翘~全开 → 全开 */
            if ((z == ZONE_CLOSED) || (z == ZONE_CLOSED_TILT))
            {
                start_motion(sys, MOT_AUTO, DIR_OPEN, l->n_tilt);
            }
            else if ((z == ZONE_TILT) || (z == ZONE_TILT_OPEN))
            {
                start_motion(sys, MOT_AUTO, DIR_OPEN, l->soft_open);
            }
            else { /* 全开：无动作 */ }
        }
        else if ((kb->evt & KEY_EVT_SHORT) != 0U)
        {
            /* B 短按：非全关 → 直达全关 */
            if (z != ZONE_CLOSED)
            {
                start_motion(sys, MOT_AUTO, DIR_CLOSE, l->soft_close);
            }
        }
        else if ((ka->evt & KEY_EVT_LONG) != 0U)
        {
            /* A 长按：开启点动 */
            if (pos < (l->soft_open - CFG_POS_TOL))
            {
                start_motion(sys, MOT_JOG, DIR_OPEN, l->soft_open);
            }
        }
        else if ((kb->evt & KEY_EVT_LONG) != 0U)
        {
            /* B 长按：关闭点动 */
            if (pos > (l->soft_close + CFG_POS_TOL))
            {
                start_motion(sys, MOT_JOG, DIR_CLOSE, l->soft_close);
            }
        }
        else { /* 无事件 */ }
    }
    else
    {
        /* SR-LRN-003 / SR-LRN-204：未学习 / 位置不可信 / 重新学习中 → 按下即点动，松开即停 */
        if (ka->pressed && !kb->pressed)
        {
            start_motion(sys, MOT_JOG, DIR_OPEN, 0);
        }
        else if (kb->pressed && !ka->pressed)
        {
            start_motion(sys, MOT_JOG, DIR_CLOSE, 0);
        }
        else { /* 无 */ }
    }
}

/**
 * @brief         重新学习触发判定（SR-KEY-204）。
 * @details       条件全部满足时累计计时：位置可信、运动空闲、电机停止、电源 ACTIVE、
 *                位于全关区间、只按住 B、按键未锁；任一不满足计时清零。
 *                计满 CFG_KEY_RELEARN_MS 后清除学习参数，以 MOT_RELEARN_CLOSE 模式关闭到机械挡点。
 * @param[in,out] sys  全局上下文
 * @return        true = 本周期已触发重新学习
 */
static bool relearn_check(SunroofSystem_t *sys)
{
    motion_state_t    *m  = &sys->motion;
    const key_state_t *ka = &sys->input.key[KEY_A];
    const key_state_t *kb = &sys->input.key[KEY_B];
    bool cond;      /* 计时条件 */

    s_relearn_seen = true;
    cond = POS_LEARN_IsTrusted(sys) && (m->mode == MOT_IDLE) && !sys->motor.running &&
           (sys->power.mode == PWR_ACTIVE) && (sys->learn.zone == ZONE_CLOSED) &&
           kb->pressed && !ka->pressed && !m->key_lock;
    if (!cond)
    {
        s_relearn_ms = 0U;
        return false;
    }
    s_relearn_ms += CFG_TASK_PERIOD_MS;
    if (s_relearn_ms < CFG_KEY_RELEARN_MS)
    {
        return false;
    }

    /* 触发：清除行程与防夹参数，忽略全关软挡点关到机械挡点（SR-LRN-201~202） */
    s_relearn_ms = 0U;
    POS_LEARN_StartRelearn(sys);
    start_motion(sys, MOT_RELEARN_CLOSE, DIR_CLOSE, 0);

    /* 进入标定循环计时：B 不松开则从 7s 继续累计到 CFG_KEY_LEARN_CYCLE_MS */
    s_cal    = CAL_HOLD;
    s_cal_ms = CFG_KEY_RELEARN_MS;
    return true;
}

/**
 * @brief         标定循环周期处理（运动中 / 空闲均调用，须在 supervise 之前）。
 * @details       - CAL_HOLD：B 仍单独按住则继续计时，满 CFG_KEY_LEARN_CYCLE_MS 且 7s 学习已完成、
 *                  运动空闲时，再次关闭撞全关机械挡点（MOT_RELEARN_CLOSE）→ CAL_STRIKE2；
 *                  B 松开 / 按下 A / 学习未完成 → 结束；
 *                - CAL_STRIKE2：电机因堵转停止 → CAL_WAIT_A，其它原因停止 → 结束；
 *                - CAL_OPEN_DWELL：停留满后一键全关到全关软挡点 → CAL_CLOSING，期间有按键事件则结束；
 *                - CAL_OPENING / CAL_CLOSING：运动回到空闲（到位 / 被停止 / 故障）→ 结束
 *                  （开启到位由 supervise 转入 CAL_OPEN_DWELL，不经过这里）。
 * @param[in,out] sys  全局上下文
 */
static void cal_task(SunroofSystem_t *sys)
{
    motion_state_t    *m  = &sys->motion;
    const key_state_t *ka = &sys->input.key[KEY_A];
    const key_state_t *kb = &sys->input.key[KEY_B];

    switch (s_cal)
    {
        case CAL_HOLD:
            if (!kb->pressed || ka->pressed)
            {
                s_cal = CAL_IDLE;               /* B 松开 / 按下 A：不进入后续流程 */
                break;
            }
            s_cal_ms += CFG_TASK_PERIOD_MS;
            if (s_cal_ms >= CFG_KEY_LEARN_CYCLE_MS)
            {
                if ((m->mode == MOT_IDLE) && !sys->motor.running && POS_LEARN_IsTrusted(sys))
                {
                    /* 7s 学习已完成（原点已定）：再次关闭撞全关机械挡点 */
                    start_motion(sys, MOT_RELEARN_CLOSE, DIR_CLOSE, 0);
                    s_cal = CAL_STRIKE2;
                }
                else
                {
                    s_cal = CAL_IDLE;           /* 学习未完成 / 仍在运动：放弃 */
                }
            }
            break;

        case CAL_STRIKE2:
            if (m->mode == MOT_IDLE)
            {
                /* 撞到机械挡点（堵转）停止 → 等待点按 A；其它原因停止 → 放弃 */
                s_cal = ((sys->motor.stop_reason == STOPR_STALL) && POS_LEARN_IsTrusted(sys))
                        ? CAL_WAIT_A : CAL_IDLE;
            }
            break;

        case CAL_OPEN_DWELL:
            if ((((ka->evt | kb->evt) & KEY_EVT_PRESS) != 0U) ||
                (m->mode != MOT_IDLE) || !POS_LEARN_IsTrusted(sys))
            {
                s_cal = CAL_IDLE;               /* 停留期间有按键 / 状态异常：放弃 */
            }
            else if (HAL_TICK_ElapsedMs(s_cal_t0) >= CFG_CAL_OPEN_DWELL_MS)
            {
                start_motion(sys, MOT_AUTO, DIR_CLOSE, sys->learn.soft_close);
                s_cal = CAL_CLOSING;
            }
            else { /* 停留中 */ }
            break;

        case CAL_OPENING:
        case CAL_CLOSING:
            if (m->mode == MOT_IDLE)
            {
                s_cal = CAL_IDLE;               /* 全关到位 / 被停止 / 故障：标定循环结束 */
            }
            break;

        case CAL_WAIT_A:                        /* 在 cal_wait_a_keys 中处理 */
        case CAL_IDLE:
        default:
            break;
    }
}

/**
 * @brief         CAL_WAIT_A 状态下的按键处理（运动空闲时调用）。
 * @details       点按 A（KEY_EVT_SHORT）→ 自动运行到标定全开位置；
 *                按下 B / 长按 A / 位置不可信 / 离开全关 → 结束等待，按普通逻辑处理。
 *                按键锁或电源非 ACTIVE 时不响应（保持等待）。
 * @param[in,out] sys  全局上下文
 * @return        true = 本周期已启动全开运动（后续按键处理跳过）
 */
static bool cal_wait_a_keys(SunroofSystem_t *sys)
{
    const key_state_t *ka = &sys->input.key[KEY_A];
    const key_state_t *kb = &sys->input.key[KEY_B];

    if (s_cal != CAL_WAIT_A)
    {
        return false;
    }
    if (!POS_LEARN_IsTrusted(sys) || (sys->learn.zone != ZONE_CLOSED))
    {
        s_cal = CAL_IDLE;
        return false;
    }
    if (sys->motion.key_lock || (sys->power.mode != PWR_ACTIVE))
    {
        return false;
    }
    if ((ka->evt & KEY_EVT_SHORT) != 0U)
    {
        start_motion(sys, MOT_AUTO, DIR_OPEN, sys->learn.soft_open);
        s_cal = CAL_OPENING;
        return true;
    }
    if (((kb->evt & KEY_EVT_PRESS) != 0U) || ((ka->evt & KEY_EVT_LONG) != 0U))
    {
        s_cal = CAL_IDLE;
    }
    return false;
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化运动管理。
 * @param[in,out] sys  全局上下文
 */
void MOTION_CTRL_Init(SunroofSystem_t *sys)
{
    sys->motion.mode     = MOT_IDLE;
    sys->motion.dir      = DIR_STOP;
    sys->motion.target   = 0;
    sys->motion.key_lock = true;        /* 上电时按键须先松开（防止卡键上电即动） */
    sys->motion.inhibit  = true;
    s_started        = false;
    s_relearn_ms     = 0U;
    s_relearn_seen   = false;
    s_ignoff_close   = false;
    s_ignoff_wait    = false;
    s_cal            = CAL_IDLE;
    s_cal_ms         = 0U;
    s_cal_t0         = 0U;
    sys->motion.ignoff_wait = false;
    s_prev_pwr       = sys->power.mode;
}

/**
 * @brief      IGN-OFF 自动关闭的条件判定。
 * @param[in]  sys  全局上下文
 * @return     true = 已学习且位置可信、不在全关、电压 / 驱动 / Hall 均正常
 */
static bool ignoff_can_close(const SunroofSystem_t *sys)
{
    return POS_LEARN_IsTrusted(sys) && (sys->learn.zone != ZONE_CLOSED) &&
           sys->power.volt_ok && !sys->drv.fault && !sys->drv.locked && !sys->hall.fault;
}

/**
 * @brief         IGN-OFF 自动关闭管理（SR-PWR-103）。
 * @details       - 电源回到 ACTIVE：结束 IGN-OFF 关闭 / 等待状态（运动本身继续，按普通一键全关处理）；
 *                - 自动关闭结束（运动回到空闲）：清状态，之后由禁止条件保持停机，pwr_mgr 休眠；
 *                - ACTIVE → PRE_SLEEP 沿：满足条件时，若已在一键全关中则接着关（不等待）；
 *                  否则停掉当前运动，进入延时等待（motion.ignoff_wait = true，pwr_mgr 不休眠）；
 *                - 等待期间条件不再满足则取消；距 IGN-OFF 满 CFG_IGNOFF_CLOSE_DELAY_MS 后启动一键全关。
 *                须在禁止条件判定之前调用。
 * @param[in,out] sys  全局上下文
 */
static void ignoff_close_check(SunroofSystem_t *sys)
{
    motion_state_t *m = &sys->motion;
    power_mode_t pm = sys->power.mode;      /* 本周期电源模式 */
    bool edge = (s_prev_pwr == PWR_ACTIVE) && (pm == PWR_PRE_SLEEP);   /* IGN-OFF 沿 */

    s_prev_pwr = pm;

    if (pm == PWR_ACTIVE)
    {
        s_ignoff_close = false;
        s_ignoff_wait  = false;
        m->ignoff_wait = false;
        return;
    }
    if (s_ignoff_close && (m->mode == MOT_IDLE))
    {
        s_ignoff_close = false;             /* 关闭完成 / 被停止：不再重试 */
    }

#if (CFG_IGNOFF_AUTO_CLOSE != 0U)
    if (edge && ignoff_can_close(sys))
    {
        if ((m->mode == MOT_AUTO) && (m->dir == DIR_CLOSE) && (m->target == sys->learn.soft_close))
        {
            /* 已在一键全关中：接着关，不等待 */
            s_ignoff_close = true;
        }
        else
        {
            /* 其它运动先停掉，延时后再启动全关 */
            if (m->mode != MOT_IDLE)
            {
                stop_motion(sys, STOPR_POWER, true);
            }
            s_ignoff_wait = true;
        }
    }

    if (s_ignoff_wait)
    {
        if (!ignoff_can_close(sys))
        {
            s_ignoff_wait = false;          /* 等待期间条件失效（电压 / 故障 / 已到全关）：取消，直接休眠 */
        }
        else if (HAL_TICK_ElapsedMs(sys->power.t_ign_off_ms) >= CFG_IGNOFF_CLOSE_DELAY_MS)
        {
            s_ignoff_wait = false;
            start_motion(sys, MOT_AUTO, DIR_CLOSE, sys->learn.soft_close);
            s_ignoff_close = true;
        }
        else { /* 等待中 */ }
    }
    m->ignoff_wait = s_ignoff_wait;
#else
    (void)edge;
#endif
}

/* ========================================================================== */
/* 内部函数：周期任务主体                                                      */
/* ========================================================================== */

/**
 * @brief         运动管理周期任务主体（按优先级处理，可能提前返回）。
 * @details       0) 按键锁解除判定、记录电机已起转；0b) IGN-OFF 自动关闭；
 *                1) 禁止条件 → 停机锁键、必要时中止学习；
 *                1b) Hall 故障 → 首次检测时停机并置位置不可信，之后允许点动；
 *                2) 双键同按 → 停止并锁键；
 *                2b) 标定循环推进；3) 运动中监视；4) 空闲时标定等待按键 / 重新学习判定 / 按键处理。
 * @param[in,out] sys  全局上下文
 */
static void motion_task_body(SunroofSystem_t *sys)
{
    motion_state_t    *m  = &sys->motion;
    const key_state_t *ka = &sys->input.key[KEY_A];
    const key_state_t *kb = &sys->input.key[KEY_B];
    stop_reason_t why;  /* 禁止原因 */

    /* 按键锁：两键均松开后解除 */
    if (m->key_lock && !ka->pressed && !kb->pressed)
    {
        m->key_lock = false;
    }
    /* 记录本次运动电机已起转（用于判断电机"自行停止"） */
    if (sys->motor.running)
    {
        s_started = true;
    }

    /* 0b) IGN-OFF 自动关闭（须在禁止条件之前，决定 PRE_SLEEP 下是否允许运动） */
    ignoff_close_check(sys);

    /* 1) 禁止条件 */
    why = inhibit_reason(sys);
    if (why != STOPR_NONE)
    {
        if ((m->mode != MOT_IDLE) || sys->motor.running)
        {
            stop_motion(sys, why, true);
        }
        else if (ka->pressed || kb->pressed)
        {
            m->key_lock = true;         /* 异常期间按住的键，恢复后需重新操作（SR-PWR-003/004） */
        }
        else { /* 无 */ }
        if (POS_LEARN_InProgress(sys) && (why != STOPR_THERMAL))
        {
            POS_LEARN_Abort(sys);       /* SR-LRN-105 / SR-PWR-004：学习失败，不写 NVM */
        }
        m->inhibit = true;
        s_cal = CAL_IDLE;               /* 标定循环中断 */
        return;
    }
    m->inhibit = false;

    /* 1b) Hall 故障（SR-FLT-004）：停机，位置不可信 */
    if (sys->hall.fault)
    {
        s_cal = CAL_IDLE;               /* 标定循环中断 */
        if (!sys->fault.hall)
        {
            /* 首次检测到：锁存故障、停机、中止学习、位置不可信 */
            sys->fault.hall = true;
            stop_motion(sys, STOPR_HALL, true);
            POS_LEARN_Abort(sys);
            POS_LEARN_SetUntrusted(sys);
        }
        else if (m->mode == MOT_IDLE)
        {
            handle_idle_keys(sys);      /* 允许再次点动（起转时会重新检测 Hall） */
        }
        else
        {
            supervise(sys);
        }
        return;
    }
    sys->fault.hall = false;

    /* 2) 双键同按（SR-KEY-005） */
    if (ka->pressed && kb->pressed)
    {
        s_cal = CAL_IDLE;               /* 标定循环中断 */
        if (m->mode != MOT_IDLE)
        {
            stop_motion(sys, STOPR_REQUEST, true);
        }
        m->key_lock = true;
        return;
    }

    /* 2b) 标定循环（20s 二次撞点 / 全开再全关）推进 */
    cal_task(sys);

    /* 3) 运动中监视 → 4) 停止时按键 */
    if (m->mode != MOT_IDLE)
    {
        supervise(sys);
    }
    /* 注意：supervise 可能已把模式切回 IDLE，因此这里重新判断而不用 else */
    if (m->mode == MOT_IDLE)
    {
        if (!cal_wait_a_keys(sys) && !relearn_check(sys))
        {
            handle_idle_keys(sys);
        }
    }
}

/**
 * @brief         运动管理周期任务。
 * @details       包装 motion_task_body：若本周期因提前返回而未执行重新学习判定，
 *                则重新学习计时清零，保证计时只在条件连续满足时累计。
 * @param[in,out] sys  全局上下文
 */
void MOTION_CTRL_Task(SunroofSystem_t *sys)
{
    s_relearn_seen = false;
    motion_task_body(sys);
    if (!s_relearn_seen)
    {
        s_relearn_ms = 0U;      /* 本周期走了禁止 / 故障 / 双键等提前返回路径：计时清零 */
    }
}