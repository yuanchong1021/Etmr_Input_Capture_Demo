/**
 * @file    pos_learn.c
 * @brief   应用层：行程学习与位置保持实现
 *
 * @details 主要职责：
 *          - 上电从 NVM 恢复学习参数与位置，判定学习状态（SR-LRN-002 / SR-LRN-303）；
 *          - 处理堵转事件：关闭方向撞全关机械挡点即确定原点并完成学习（SR-LRN-101~105），
 *            起翘 / 全开位置由宏 CFG_POS_N_TILT / CFG_POS_N_OPEN 标定，不再撞全开机械挡点；
 *          - 运动前写"运动中"标记、停稳后写可信位置（SR-LRN-302 / 303）；
 *          - 到位停止后按偏差闭环修正惯性超程提前量（SR-LRN-153）；
 *          - 计算位置区间与单次运行超时上限。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "pos_learn.h"
#include "hall_sensor.h"
#include "anti_pinch.h"
#include "nvm_mgr.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 标定参数编译期检查（原 SR-LRN-103 运行时 N_Full 合理性检查）                 */
/* ========================================================================== */
#if (CFG_POS_N_TILT <= (CFG_POS_DELTA_CLOSE + CFG_POS_TOL))
#error "CFG_POS_N_TILT 必须大于全关软挡点 CFG_POS_DELTA_CLOSE + CFG_POS_TOL"
#endif
#if (CFG_POS_N_OPEN <= (CFG_POS_N_TILT + CFG_POS_TOL))
#error "CFG_POS_N_OPEN 必须大于起翘位置 CFG_POS_N_TILT + CFG_POS_TOL"
#endif
#if (CFG_POS_N_OPEN > 0xFFFF)
#error "CFG_POS_N_OPEN 超出 NVM n_full 字段（u16）范围"
#endif

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static bool s_was_running;          /* 上周期电机是否在运行（检测停止沿） */
static bool s_save_pending;         /* 停止后待保存 */
static bool s_ovr_pending;          /* 停止后待测惯性超程 */
static s32  s_stop_target;          /* 自动到位停止时的目标位置 */
static motion_dir_t s_stop_dir;     /* 到位停止时的运动方向 */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief         装载标定的行程参数（学习完成 / 上电恢复已学习时调用）。
 * @details       全关软挡点 = ΔClose；起翘位置 = CFG_POS_N_TILT；全开软挡点 = CFG_POS_N_OPEN；
 *                n_full 记为全开位置，全行程用时取 CFG_POS_T_FULL_MS。
 *                均为宏标定值，NVM 中的旧值不参与计算，改宏后无需重新学习即生效。
 * @param[in,out] sys  全局上下文（写 n_full / soft_close / soft_open / n_tilt / t_full_ms）
 */
static void apply_geometry(SunroofSystem_t *sys)
{
    sys->learn.n_full     = CFG_POS_N_OPEN;
    sys->learn.soft_close = CFG_POS_DELTA_CLOSE;
    sys->learn.soft_open  = CFG_POS_N_OPEN;
    sys->learn.n_tilt     = CFG_POS_N_TILT;
    sys->learn.t_full_ms  = (u16)CFG_POS_T_FULL_MS;
}

/**
 * @brief         清除行程与防夹学习参数（回到未学习的参数状态）。
 * @param[in,out] sys  全局上下文
 * @note          不修改学习状态 status，由调用方设置。
 */
static void clear_geometry(SunroofSystem_t *sys)
{
    sys->learn.n_full     = 0;
    sys->learn.soft_close = 0;
    sys->learn.soft_open  = 0;
    sys->learn.n_tilt     = CFG_POS_N_TILT;
    sys->learn.t_full_ms  = 0U;
    sys->learn.ap_seed_us = 0U;
}

/**
 * @brief         把当前学习参数与位置写入 NVM。
 * @details       已学习（含位置不可信）时写学习标志与行程参数；pos_valid 为 true 时
 *                同时写"位置可信"标志。未学习时行程参数写 0。写失败置 fault.nvm。
 * @param[in,out] sys        全局上下文
 * @param[in]     pos_valid  当前位置是否可信（停稳时为 true，运动前标记为 false）
 * @return        NVM_MGR_Save 的返回值
 */
static ret_t save(SunroofSystem_t *sys, bool pos_valid)
{
    nvm_data_t d;   /* 待保存数据 */
    ret_t r;
    bool learned = (sys->learn.status == LRN_LEARNED) || (sys->learn.status == LRN_POS_UNTRUSTED);

    d.flags      = (u8)((learned ? NVM_FLAG_LEARNED : 0U) |
                        ((learned && pos_valid) ? NVM_FLAG_POS_VALID : 0U));
    d.pos        = sys->hall.pos;
    d.n_full     = learned ? (u16)sys->learn.n_full : 0U;
    d.t_full_ms  = learned ? sys->learn.t_full_ms : 0U;
    d.ap_seed_us = learned ? sys->learn.ap_seed_us : 0U;
    d.ovr_open   = sys->learn.ovr_open;
    d.ovr_close  = sys->learn.ovr_close;
    r = NVM_MGR_Save(&d);
    sys->fault.nvm = (r != RET_OK);
    return r;
}

/**
 * @brief      惯性超程提前量修正。
 * @details    ovr += err / 2，并限幅到 [0, CFG_POS_OVERRUN_MAX]。
 * @param[in]  ovr  当前提前量
 * @param[in]  err  到位偏差（越过目标为正，未到为负）
 * @return     修正后的提前量
 */
static u16 ovr_adapt(u16 ovr, s32 err)
{
    s32 v = (s32)ovr + (err / 2);
    if (v < 0) { v = 0; }
    if (v > CFG_POS_OVERRUN_MAX) { v = CFG_POS_OVERRUN_MAX; }
    return (u16)v;
}

/* ========================================================================== */
/* 对外接口（查询）                                                            */
/* ========================================================================== */

/**
 * @brief      计算位置所在区间。
 * @details    判定顺序：全关 → 全开 → 起翘（± 容差）→ 全关~起翘 / 起翘~全开。
 * @param[in]  sys  全局上下文
 * @param[in]  pos  位置
 * @return     区间
 */
pos_zone_t POS_LEARN_Zone(const SunroofSystem_t *sys, s32 pos)
{
    const learn_state_t *l = &sys->learn;

    if (l->status != LRN_LEARNED)               { return ZONE_UNKNOWN; }
    if (pos <= (l->soft_close + CFG_POS_TOL))   { return ZONE_CLOSED; }
    if (pos >= (l->soft_open - CFG_POS_TOL))    { return ZONE_OPEN; }
    if ((pos >= (l->n_tilt - CFG_POS_TOL)) && (pos <= (l->n_tilt + CFG_POS_TOL)))
    {
        return ZONE_TILT;
    }
    return (pos < l->n_tilt) ? ZONE_CLOSED_TILT : ZONE_TILT_OPEN;
}

/**
 * @brief      位置是否可信。
 * @param[in]  sys  全局上下文
 * @return     true = 已学习且不在重新学习流程中
 */
bool POS_LEARN_IsTrusted(const SunroofSystem_t *sys)
{
    return (sys->learn.status == LRN_LEARNED) && !sys->learn.relearn;
}

/**
 * @brief      学习流程是否进行中。
 * @param[in]  sys  全局上下文
 * @return     true = 处于重新学习流程（已清除参数、尚未撞到全关机械挡点）
 */
bool POS_LEARN_InProgress(const SunroofSystem_t *sys)
{
    return sys->learn.relearn;
}

/**
 * @brief      计算本次运行超时上限（SR-FLT-005）。
 * @details    位置不可信或未记录全行程用时：取 CFG_RUN_MAX_UNLEARNED_MS；
 *             否则取全行程用时 × CFG_RUN_MAX_FACTOR_PCT%，且不小于 CFG_RUN_MAX_MIN_MS。
 * @param[in]  sys  全局上下文
 * @return     超时上限（ms）
 */
u32 POS_LEARN_MaxRuntime(const SunroofSystem_t *sys)
{
    u32 t;
    if (!POS_LEARN_IsTrusted(sys) || (sys->learn.t_full_ms == 0U))
    {
        return CFG_RUN_MAX_UNLEARNED_MS;
    }
    t = ((u32)sys->learn.t_full_ms * CFG_RUN_MAX_FACTOR_PCT) / 100U;
    return (t < CFG_RUN_MAX_MIN_MS) ? CFG_RUN_MAX_MIN_MS : t;
}

/* ========================================================================== */
/* 对外接口（流程）                                                            */
/* ========================================================================== */

/**
 * @brief         初始化：读 NVM、判定学习状态、初始化 Hall 计数。
 * @param[in,out] sys  全局上下文
 */
void POS_LEARN_Init(SunroofSystem_t *sys)
{
    nvm_data_t d;                   /* NVM 读出数据 */
    s32 pos = 0;                    /* 位置初值（无有效数据时为 0） */
    ret_t r = NVM_MGR_Init(&d);

    /* 默认：未学习、参数清零、提前量取初值 */
    clear_geometry(sys);
    sys->learn.relearn   = false;
    sys->learn.ovr_open  = CFG_POS_OVERRUN_INIT;
    sys->learn.ovr_close = CFG_POS_OVERRUN_INIT;
    sys->learn.status    = LRN_UNLEARNED;

    /* SR-LRN-002：数据有效（CRC）且学习标志置位 → 已学习（行程参数取宏标定值） */
    if ((r == RET_OK) && ((d.flags & NVM_FLAG_LEARNED) != 0U))
    {
        sys->learn.ap_seed_us = d.ap_seed_us;
        /* 提前量超出上限视为异常值，保留初值 */
        if ((d.ovr_open  <= CFG_POS_OVERRUN_MAX)) { sys->learn.ovr_open  = d.ovr_open; }
        if ((d.ovr_close <= CFG_POS_OVERRUN_MAX)) { sys->learn.ovr_close = d.ovr_close; }
        apply_geometry(sys);
        pos = d.pos;

        if ((d.flags & NVM_FLAG_POS_VALID) != 0U)
        {
            sys->learn.status = LRN_LEARNED;
        }
        else
        {
            /* SR-LRN-303：运动中异常复位 / 掉电，位置不可信 */
#if (CFG_POS_LOST_STRATEGY == 0)
            clear_geometry(sys);
            sys->learn.status = LRN_UNLEARNED;
#else
            sys->learn.status = LRN_POS_UNTRUSTED;
#endif
        }
    }
    sys->fault.nvm = false;

    /* 用恢复的位置初始化 Hall 计数 */
    HALL_SENSOR_Init(sys, pos);
    sys->learn.zone = POS_LEARN_Zone(sys, pos);

    s_was_running   = false;
    s_save_pending  = false;
    s_ovr_pending   = false;
    s_stop_target   = pos;
    s_stop_dir      = DIR_STOP;
}

/**
 * @brief         运动开始前写"运动中"标记。
 * @param[in,out] sys  全局上下文
 */
void POS_LEARN_OnMotionStart(SunroofSystem_t *sys)
{
    const nvm_data_t *last = NVM_MGR_Last();    /* NVM 中最近一次数据 */

    /* 已学习且 NVM 中位置标记为可信 → 先写"运动中"（位置无效）标记 */
    if ((sys->learn.status == LRN_LEARNED) && ((last->flags & NVM_FLAG_POS_VALID) != 0U))
    {
        (void)save(sys, false);
    }
}

/**
 * @brief         登记到位停止，待停稳后修正提前量。
 * @param[in,out] sys     全局上下文
 * @param[in]     target  目标位置
 */
void POS_LEARN_OnTargetStop(SunroofSystem_t *sys, s32 target)
{
    s_ovr_pending = true;
    s_stop_target = target;
    s_stop_dir    = sys->motor.last_dir;
}

/**
 * @brief         处理堵转事件。
 * @details       关闭方向堵转（撞全关机械挡点）：
 *                - 未学习 / 重新学习中：置原点（位置清 0），装载标定行程参数，
 *                  学习完成并写 NVM → LEVT_LEARN_OK；
 *                - 位置不可信：置原点并恢复已学习 → LEVT_ORIGIN_RESTORED；
 *                - 已学习且在原点区内：校正原点 → LEVT_ORIGIN_CORRECTED。
 *                开启方向堵转不参与学习（全开位置由 CFG_POS_N_OPEN 标定）。
 * @param[in,out] sys  全局上下文
 * @param[in]     dir  堵转方向
 * @return        学习事件
 */
learn_evt_t POS_LEARN_OnStall(SunroofSystem_t *sys, motion_dir_t dir)
{
    learn_state_t *l = &sys->learn;

    if (dir != DIR_CLOSE)
    {
        return LEVT_NONE;
    }

    switch (l->status)
    {
        case LRN_UNLEARNED:
            /* SR-LRN-102：关闭方向堵转 = 原点，学习一步完成 */
            HALL_SENSOR_SetPos(sys, 0);
            apply_geometry(sys);
            l->ap_seed_us = 0U;         /* 防夹基准在第一次完整一键全关时装载 */
            l->status  = LRN_LEARNED;
            l->relearn = false;
            (void)save(sys, true);
            return LEVT_LEARN_OK;

        case LRN_POS_UNTRUSTED:
            /* 机械挡点即原点：位置恢复可信 */
            HALL_SENSOR_SetPos(sys, 0);
            l->status = LRN_LEARNED;
            s_save_pending = true;
            return LEVT_ORIGIN_RESTORED;

        case LRN_LEARNED:
        default:
            if (sys->hall.pos <= CFG_POS_ORIGIN_ZONE)
            {
                HALL_SENSOR_SetPos(sys, 0);         /* SR-LRN-304 校正累计误差 */
                s_save_pending = true;
                return LEVT_ORIGIN_CORRECTED;
            }
            return LEVT_NONE;
    }
}

/**
 * @brief         中止学习流程（不写 NVM）。
 * @param[in,out] sys  全局上下文
 * @note          学习已改为一步完成，无中间状态需要回退；relearn 标志保持不变：
 *                重新学习过程中被中断时仍按未学习处理，下次关闭堵转即完成学习。
 */
void POS_LEARN_Abort(SunroofSystem_t *sys)
{
    (void)sys;
}

/**
 * @brief         触发重新学习。
 * @param[in,out] sys  全局上下文
 */
void POS_LEARN_StartRelearn(SunroofSystem_t *sys)
{
    clear_geometry(sys);
    sys->learn.status  = LRN_UNLEARNED;
    sys->learn.relearn = true;
    (void)save(sys, false);                     /* NVM 中清除学习标志 */
}

/**
 * @brief         标记位置不可信并写 NVM（仅已学习时）。
 * @param[in,out] sys  全局上下文
 */
void POS_LEARN_SetUntrusted(SunroofSystem_t *sys)
{
    if (sys->learn.status == LRN_LEARNED)
    {
        sys->learn.status = LRN_POS_UNTRUSTED;
        (void)save(sys, false);
    }
}

/**
 * @brief         立即保存当前可信位置（休眠前）。
 * @param[in,out] sys  全局上下文
 */
void POS_LEARN_SaveNow(SunroofSystem_t *sys)
{
    if (sys->learn.status == LRN_LEARNED)
    {
        (void)save(sys, true);
    }
    s_save_pending = false;
}

/**
 * @brief         学习 / 位置周期任务。
 * @details       1. 检测运行 → 停止沿，登记待保存；
 *                2. 停止且计数稳定后：先修正提前量，再保存可信位置；
 *                3. 更新当前区间。
 * @param[in,out] sys  全局上下文
 */
void POS_LEARN_Task(SunroofSystem_t *sys)
{
    bool running = sys->motor.running;  /* 本周期电机运行状态 */

    /* 运行 → 停止：登记待保存 */
    if (s_was_running && !running)
    {
        s_save_pending = true;
    }
    s_was_running = running;

    /* 停止且计数稳定（SR-LRN-302） */
    if (!running && sys->hall.settled &&
        ((sys->motor.fsm == MFSM_IDLE) || (sys->motor.fsm == MFSM_FAULT)))
    {
        if (s_ovr_pending)
        {
            /*
             * 提前量闭环自学习（SR-LRN-153）：停稳后位置相对目标的偏差
             * （越过为正）按 1/2 修正提前量，同时吸收电机惯性与 5ms 检测延迟。
             */
            if (s_stop_dir == DIR_OPEN)
            {
                sys->learn.ovr_open = ovr_adapt(sys->learn.ovr_open, sys->hall.pos - s_stop_target);
            }
            else if (s_stop_dir == DIR_CLOSE)
            {
                sys->learn.ovr_close = ovr_adapt(sys->learn.ovr_close, s_stop_target - sys->hall.pos);
            }
            else { /* 无 */ }
            s_ovr_pending = false;
        }
        if (s_save_pending)
        {
            s_save_pending = false;
            if (sys->learn.status == LRN_LEARNED)
            {
                (void)save(sys, true);
            }
        }
    }

    sys->learn.zone = POS_LEARN_Zone(sys, sys->hall.pos);
}