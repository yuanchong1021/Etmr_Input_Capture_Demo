/**
 * @file    vbat_sense.c
 * @brief   服务层：电源电压采样实现
 *
 * @details 处理链：
 *            ADC 原始值 ──► RawToMv ──► 一阶 IIR 滤波（×16 定点）──► vbat_mv
 *                                                   │
 *                                                   ├─► 50ms 窗口阶跃检测 ──► vstep
 *                                                   └─► 越限判定（时间确认 + 恢复回差）──► volt_ok / volt_state
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "vbat_sense.h"
#include "hal_adc.h"
#include "cfg_board.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 宏定义                                                                      */
/* ========================================================================== */
/** 越限 / 恢复确认所需的连续采样次数（向上取整） */
#define VFILT_TICKS     ((CFG_VBAT_FILTER_MS + CFG_TASK_PERIOD_MS - 1U) / CFG_TASK_PERIOD_MS)
#define VSTEP_TICKS     (50U / CFG_TASK_PERIOD_MS)              /* 50ms 窗口 */
/** 检测到电压阶跃后保持 vstep = true 的采样次数 */
#define VSTEP_HOLD_TICKS (CFG_AP_VSTEP_HOLD_MS / CFG_TASK_PERIOD_MS)

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static u32  s_filt_x16;         /* 滤波值 ×16（定点） */
static bool s_first;            /* 首次采样标志（首次直接装载滤波器） */
static u8   s_err_cnt;          /* ADC 连续读失败次数 */
static u8   s_abn_cnt;          /* 越限连续计数 */
static u8   s_rec_cnt;          /* 恢复连续计数 */
static u16  s_hist[VSTEP_TICKS];/* 阶跃检测环形缓冲（最近 50ms 的滤波电压） */
static u8   s_hist_idx;         /* 环形缓冲写指针（同时指向最旧的样本） */
static u8   s_vstep_hold;       /* vstep 剩余保持次数 */

/* ========================================================================== */
/* 对外接口（换算）                                                            */
/* ========================================================================== */

/**
 * @brief      ADC 原始值换算为电源电压。
 * @details    V_adc = raw × Vref / 满量程；V_bat = V_adc × 分母 / 分子 + 二极管压降补偿。
 * @param[in]  raw  12 bit ADC 原始值
 * @return     电源电压（mV），饱和到 0xFFFF
 */
u16 VBAT_SENSE_RawToMv(u16 raw)
{
    u32 v_adc = ((u32)raw * BOARD_ADC_VREF_MV) / BOARD_ADC_FULL_SCALE;                      /* ADC 引脚电压 */
    u32 v_bat = (v_adc * BOARD_VBAT_DIV_DEN) / BOARD_VBAT_DIV_NUM + BOARD_VBAT_DIODE_MV;    /* 还原分压前电压 */
    return (v_bat > 0xFFFFU) ? 0xFFFFU : (u16)v_bat;
}

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      按阈值对电压做瞬时分类（不含时间确认与回差）。
 * @param[in]  mv   滤波后电压（mV）
 * @param[in]  sat  ADC 采样是否饱和
 * @return     VOLT_UNDER / VOLT_OVER / VOLT_NORMAL
 * @note       饱和是否按过压处理由 CFG_VBAT_SAT_AS_OV 决定。
 */
static volt_state_t classify_raw(u16 mv, bool sat)
{
    if (sat && (CFG_VBAT_SAT_AS_OV != 0U)) { return VOLT_OVER; }
    if (mv < CFG_VBAT_UV_MV)               { return VOLT_UNDER; }
    if (mv > CFG_VBAT_OV_MV)               { return VOLT_OVER; }
    return VOLT_NORMAL;
}

/**
 * @brief      判断电压是否处于恢复回差带内（SR-PWR-003）。
 * @param[in]  mv  滤波后电压（mV）
 * @return     true = 位于 [UV + 回差, OV − 回差] 区间内
 */
static bool in_recover_band(u16 mv)
{
    return (mv >= (CFG_VBAT_UV_MV + CFG_VBAT_HYST_MV)) &&
           (mv <= (CFG_VBAT_OV_MV - CFG_VBAT_HYST_MV));
}

/**
 * @brief         电压阶跃检测（SR-AP-006，供防夹冻结积分）。
 * @details       环形缓冲保存最近 50ms 的电压，把新样本与 50ms 前的样本比较，
 *                差值 ≥ CFG_AP_VSTEP_MV 即判阶跃，并保持 VSTEP_HOLD_TICKS 个周期。
 * @param[in,out] sys  全局上下文；写 sys->power.vstep
 * @param[in]     mv   本次滤波后电压（mV）
 */
static void vstep_update(SunroofSystem_t *sys, u16 mv)
{
    u16 old = s_hist[s_hist_idx];   /* 50ms 前的样本（即将被覆盖） */
    u16 diff;                       /* 电压变化绝对值 */

    /* 写入新样本并移动写指针 */
    s_hist[s_hist_idx] = mv;
    s_hist_idx = (u8)((s_hist_idx + 1U) % VSTEP_TICKS);

    diff = (mv > old) ? (u16)(mv - old) : (u16)(old - mv);
    if (diff >= CFG_AP_VSTEP_MV)
    {
        s_vstep_hold = (u8)VSTEP_HOLD_TICKS;    /* 检测到阶跃：重新装载保持时间 */
    }
    else if (s_vstep_hold > 0U)
    {
        s_vstep_hold--;                         /* 保持期倒计时 */
    }
    else { /* 稳定 */ }
    sys->power.vstep = (s_vstep_hold > 0U);
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化电压采样模块。
 * @param[in,out] sys  全局上下文
 */
void VBAT_SENSE_Init(SunroofSystem_t *sys)
{
    u8 i;

    HAL_ADC_Init();
    /* 内部状态清零 */
    s_filt_x16 = 0U;
    s_first = true;
    s_err_cnt = 0U;
    s_abn_cnt = 0U;
    s_rec_cnt = 0U;
    s_hist_idx = 0U;
    s_vstep_hold = 0U;
    for (i = 0U; i < VSTEP_TICKS; i++) { s_hist[i] = 0U; }

    /* 对外输出：首次确认前视为无效 */
    sys->power.vbat_mv    = 0U;
    sys->power.vbat_sat   = false;
    sys->power.volt_state = VOLT_INVALID;
    sys->power.volt_ok    = false;
    sys->power.vstep      = false;
}

/**
 * @brief         电压采样周期任务。
 * @param[in,out] sys  全局上下文
 */
void VBAT_SENSE_Task(SunroofSystem_t *sys)
{
    u16 raw = 0U;           /* ADC 原始值 */
    u16 mv;                 /* 电压（先为瞬时值，滤波后为滤波值） */
    volt_state_t inst;      /* 瞬时分类结果 */
    u8 i;

    /* ---- 采样：失败计数，连续失败达到上限判电压无效 ---- */
    if (HAL_ADC_ReadVbatRaw(&raw) != RET_OK)
    {
        if (s_err_cnt < 0xFFU) { s_err_cnt++; }
        if (s_err_cnt >= CFG_VBAT_ADC_ERR_MAX)
        {
            sys->power.volt_state = VOLT_INVALID;
            sys->power.volt_ok    = false;
        }
        return;
    }
    s_err_cnt = 0U;
    sys->power.vbat_sat = (raw >= BOARD_ADC_SAT_RAW);
    mv = VBAT_SENSE_RawToMv(raw);

    /* 一阶滤波 y += (x − y) / 2^k，首次直接装载 */
    if (s_first)
    {
        s_first = false;
        s_filt_x16 = (u32)mv << 4;
        /* 阶跃历史用首个样本填满，避免上电即误判阶跃 */
        for (i = 0U; i < VSTEP_TICKS; i++) { s_hist[i] = mv; }
    }
    else
    {
        s32 diff = (s32)((u32)mv << 4) - (s32)s_filt_x16;   /* 有符号偏差（×16） */
        s_filt_x16 = (u32)((s32)s_filt_x16 + (diff >> CFG_VBAT_IIR_SHIFT));
    }
    mv = (u16)(s_filt_x16 >> 4);
    sys->power.vbat_mv = mv;
    vstep_update(sys, mv);

    /* ---- 越限 / 恢复判定 ---- */
    inst = classify_raw(mv, sys->power.vbat_sat);

    if (sys->power.volt_ok)
    {
        /* 正常 → 异常：持续 VFILT_TICKS */
        if (inst != VOLT_NORMAL)
        {
            if (++s_abn_cnt >= VFILT_TICKS)
            {
                s_abn_cnt = 0U;
                sys->power.volt_ok    = false;
                sys->power.volt_state = inst;
            }
        }
        else
        {
            s_abn_cnt = 0U;
        }
    }
    else
    {
        /* 异常 / 无效 → 正常：需进入回差带并持续 VFILT_TICKS（SR-PWR-003） */
        if ((inst == VOLT_NORMAL) && in_recover_band(mv))
        {
            if (++s_rec_cnt >= VFILT_TICKS)
            {
                s_rec_cnt = 0U;
                sys->power.volt_ok    = true;
                sys->power.volt_state = VOLT_NORMAL;
            }
        }
        else
        {
            s_rec_cnt = 0U;
            /* 仍处于异常：更新具体异常类型（欠压 / 过压） */
            if (inst != VOLT_NORMAL)
            {
                sys->power.volt_state = inst;
            }
        }
    }
}

/**
 * @brief   关闭电压采样（休眠前调用）。
 */
void VBAT_SENSE_Deinit(void)
{
    HAL_ADC_Deinit();
}
