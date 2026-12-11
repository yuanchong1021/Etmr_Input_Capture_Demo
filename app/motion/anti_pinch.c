/**
 * @file    anti_pinch.c
 * @brief   应用层：防夹算法实现
 *
 * @details 注意：本算法阈值（CFG_AP_ACC_LIMIT / CFG_AP_HARD_PM / CFG_AP_ABS_RATIO_PM）
 *          与 100N 夹持力的对应关系必须按 GB 11552 / 主机厂规范在实车工装上标定（SR-AP-002/012）。
 *
 *          每个 5 ms 周期最多处理一个新样本（Hall 边沿计数有变化才算新样本），处理流程：
 *            采样门限 → 归一化 Pn → 统计（学习 / 完整关闭）→ 屏蔽区判断
 *            → 快速滤波 → 偏差 e → 基准自适应 → 电压阶跃冻结 → 积分 → 三重判定
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "anti_pinch.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static u32  s_last_edge;        /* 上次处理时的边沿计数 */
static bool s_first;            /* 解除屏蔽后的第一个样本 */
/* 学习统计 */
static bool s_lrn_on;           /* 学习统计进行中 */
static u32  s_lrn_sum;          /* 学习期间 Pn 累加和 */
static u32  s_lrn_n;            /* 学习期间样本数 */
/* 本次运行统计（完整关闭后更新学习基准） */
static u32  s_run_sum;          /* 本次关闭运动 Pn 累加和 */
static u32  s_run_n;            /* 本次关闭运动样本数 */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      计算归一化 Hall 周期 Pn。
 * @details    Veff = Vbat × duty / 1000；Pn = P × Veff / Vref。
 *             电压与参考电压都先除以 10，防止 32 位乘法溢出。
 *             归一化后，电源电压变化引起的转速变化不会被误判为负载变化。
 * @param[in]  sys  全局上下文
 * @return     归一化周期（us 量纲）
 */
static u32 normalize(const SunroofSystem_t *sys)
{
    u32 veff = ((u32)sys->power.vbat_mv * sys->drv.duty_pm) / 1000U;   /* 等效电压（mV） */
    return (sys->hall.period_us * (veff / 10U)) / (CFG_AP_VREF_MV / 10U);
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化防夹模块。
 * @param[in,out] sys  全局上下文
 */
void AP_Init(SunroofSystem_t *sys)
{
    sys->ap.active    = false;
    sys->ap.armed     = false;
    sys->ap.triggered = false;
    sys->ap.base      = 0U;
    sys->ap.fast      = 0U;
    sys->ap.acc       = 0U;
    sys->ap.excess_pm = 0U;
    s_lrn_on = false;
    s_lrn_sum = 0U;
    s_lrn_n = 0U;
    s_run_sum = 0U;
    s_run_n = 0U;
}

/**
 * @brief         启用本次关闭运动的防夹判定。
 * @details       清积分与触发标志，下一个有效样本作为基准初值，并清本次运行统计。
 * @param[in,out] sys  全局上下文
 */
void AP_Start(SunroofSystem_t *sys)
{
    sys->ap.active    = true;
    sys->ap.armed     = false;
    sys->ap.triggered = false;
    sys->ap.acc       = 0U;
    sys->ap.excess_pm = 0U;
    s_first   = true;
    s_last_edge = sys->hall.edge_cnt;
    s_run_sum = 0U;
    s_run_n   = 0U;
}

/**
 * @brief         停止防夹判定。
 * @param[in,out] sys  全局上下文
 */
void AP_Stop(SunroofSystem_t *sys)
{
    sys->ap.active = false;
    sys->ap.armed  = false;
}

/**
 * @brief   开始学习统计。
 */
void AP_LearnBegin(void)
{
    s_lrn_on  = true;
    s_lrn_sum = 0U;
    s_lrn_n   = 0U;
}

/**
 * @brief   结束学习统计并返回平均值。
 * @return  学习基准（0 = 无样本）
 */
u16 AP_LearnEnd(void)
{
    u32 avg = (s_lrn_n > 0U) ? (s_lrn_sum / s_lrn_n) : 0U;    /* 平均 Pn */
    s_lrn_on = false;
    return (avg > 0xFFFFU) ? 0xFFFFU : (u16)avg;
}

/**
 * @brief         完整关闭后更新学习基准。
 * @details       样本数不足 8 个不更新（统计不可靠）；基准为 0 时直接装载，
 *                否则按 1/2^CFG_AP_SEED_SHIFT 向本次平均值靠拢。
 * @param[in,out] sys  全局上下文
 */
void AP_OnCloseComplete(SunroofSystem_t *sys)
{
    u32 avg;    /* 本次关闭平均 Pn */
    s32 seed;   /* 更新后的基准（有符号运算） */

    if (s_run_n < 8U)
    {
        return;
    }
    avg  = s_run_sum / s_run_n;
    seed = (s32)sys->learn.ap_seed_us;
    if (seed == 0)
    {
        seed = (s32)avg;
    }
    else
    {
        seed += ((s32)avg - seed) >> CFG_AP_SEED_SHIFT;
    }
    sys->learn.ap_seed_us = (seed > 0xFFFF) ? 0xFFFFU : (u16)seed;
}

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      判断本周期是否有可用的新样本。
 * @details    条件：电机运行中、Hall 周期有效、已过起动屏蔽时间、且有新的 Hall 边沿。
 *             与是否启用防夹无关，学习统计也使用该门限。
 * @param[in]  sys  全局上下文
 * @return     true = 有新样本
 */
static bool sample_ok(const SunroofSystem_t *sys)
{
    return sys->motor.running && sys->hall.period_valid &&
           (sys->motor.runtime_ms >= CFG_AP_BLANK_MS) &&
           (sys->hall.edge_cnt != s_last_edge);
}

/* ========================================================================== */
/* 对外接口（周期任务）                                                        */
/* ========================================================================== */

/**
 * @brief         防夹周期任务。
 * @param[in,out] sys  全局上下文
 */
void AP_Task(SunroofSystem_t *sys)
{
    ap_state_t *ap = &sys->ap;          /* 防夹状态简写 */
    u32 pn;                             /* 本次归一化周期 */
    bool new_sample = sample_ok(sys);   /* 是否有新样本 */

    if (!new_sample)
    {
        if (!sys->motor.running) { ap->armed = false; }
        return;
    }
    s_last_edge = sys->hall.edge_cnt;
    pn = normalize(sys);
    if (pn == 0U)
    {
        return;     /* 占空比 / 电压为 0 等异常样本，丢弃 */
    }

    /* ---- 统计（学习 / 完整关闭后的基准更新） ---- */
    if (s_lrn_on && (sys->motor.actual == DIR_OPEN))
    {
        s_lrn_sum += pn;
        s_lrn_n++;
    }
    if (sys->motor.actual == DIR_CLOSE)
    {
        s_run_sum += pn;
        s_run_n++;
    }

    /* ---- 防夹判定 ---- */
    if (!ap->active || (sys->motor.actual != DIR_CLOSE) ||
        (sys->hall.pos <= (sys->learn.soft_close + CFG_AP_MASK_CNT)))
    {
        ap->armed = false;                      /* 屏蔽区（SR-AP-007）*/
        return;
    }
    ap->armed = true;

    /* 快速滤波：首样本直接装载基准与滤波值 */
    if (s_first)
    {
        s_first  = false;
        ap->base = pn;
        ap->fast = pn;
        ap->acc  = 0U;
    }
    else
    {
        s32 d = (s32)pn - (s32)ap->fast;        /* 新样本与滤波值之差 */
        ap->fast = (u32)((s32)ap->fast + (d >> CFG_AP_FAST_SHIFT));
    }

    /* 偏差 e = (Pf − Pb) / Pb（‰），只统计变慢方向 */
    if (ap->fast > ap->base)
    {
        u32 e = ((ap->fast - ap->base) * 1000U) / ap->base;
        ap->excess_pm = (e > 0xFFFFU) ? 0xFFFFU : (u16)e;
    }
    else
    {
        ap->excess_pm = 0U;
    }

    /* 基准自适应：只在偏差较小时缓慢跟随（向下总是跟随） */
    if ((ap->excess_pm < CFG_AP_TRACK_BAND_PM) || (ap->fast < ap->base))
    {
        s32 d = (s32)ap->fast - (s32)ap->base;  /* 滤波值与基准之差 */
        ap->base = (u32)((s32)ap->base + (d >> CFG_AP_BASE_SHIFT));
        if (ap->base == 0U) { ap->base = 1U; }  /* 防止后续除 0 */
    }

    /* 电压阶跃：冻结积分并衰减（SR-AP-006） */
    if (sys->power.vstep)
    {
        ap->acc = (ap->acc * 7U) / 8U;
        return;
    }

    /* 积分：超出噪声带的部分累加，否则按 7/8 衰减 */
    if (ap->excess_pm > CFG_AP_NOISE_PM)
    {
        ap->acc += (u32)(ap->excess_pm - CFG_AP_NOISE_PM);
    }
    else
    {
        ap->acc = (ap->acc * 7U) / 8U;
    }

    /* 三重判定：积分超限 / 瞬时偏差超限（硬物）/ 超过学习基准绝对比值（起步即夹） */
    if ((ap->acc >= CFG_AP_ACC_LIMIT) ||
        (ap->excess_pm >= CFG_AP_HARD_PM) ||
        ((sys->learn.ap_seed_us != 0U) &&
         (pn > (((u32)sys->learn.ap_seed_us * CFG_AP_ABS_RATIO_PM) / 1000U))))
    {
        ap->triggered = true;                   /* 由 motion_ctrl 停机并反转（SR-AP-008） */
        ap->active    = false;
        ap->armed     = false;
    }
}
