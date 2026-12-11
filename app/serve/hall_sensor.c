/**
 * @file    hall_sensor.c
 * @brief   服务层：Hall 位置计数实现
 *
 * @details 正交解码表（levels: bit0 = HALL_01, bit1 = HALL_02）
 *            正向序列：00 → 01 → 11 → 10 → 00
 *            相邻态 +1 / −1；两位同时变化为非法跳变：按上一次方向补 ±2 并计数非法次数。
 *          中断只改本文件内的 volatile 变量；任务里关中断拷贝到 sys->hall。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hall_sensor.h"
#include "hal_hall.h"
#include "hal_tick.h"
#include "interrupt_manager.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 宏定义                                                                      */
/* ========================================================================== */
/** 一个 Hall 周期包含的计数边沿数：双 Hall 为 4，单 Hall（仅 HALL_01 双沿）为 2 */
#if (CFG_HALL_DUAL != 0)
#define EDGES_PER_CYCLE  (4U)
#else
#define EDGES_PER_CYCLE  (2U)
#endif

/* ========================================================================== */
/* 模块内常量                                                                  */
/* ========================================================================== */
#if (CFG_HALL_DUAL != 0)
/* qdec[prev][cur]：+1 / -1 / 0（不变）/ 2（非法） */
static const s8 s_qdec[4][4] = {
    /* cur:  00  01  10  11 */
    /*00*/ {  0, +1, -1,  2 },
    /*01*/ { -1,  0,  2, +1 },
    /*10*/ { +1,  2,  0, -1 },
    /*11*/ {  2, -1, +1,  0 },
};
#endif

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
/* ---- 中断共享数据 ---- */
static volatile s32 s_pos;                  /* 当前位置（Hall 计数） */
static volatile u32 s_edges;                /* 累计有效计数边沿数 */
static volatile u32 s_period_us;            /* 最近一个 Hall 周期（us） */
static volatile u8  s_dt_n;                 /* 本次运行已采到的间隔数（封顶） */
static volatile u16 s_ch_edges[2];          /* 各通道累计边沿数（Hall 故障判定用） */
static volatile u16 s_invalid;              /* 累计非法跳变次数 */
static volatile u32 s_ms_last;              /* 最近一次有效边沿的毫秒时刻 */
static volatile motion_dir_t s_drive_dir;   /* 当前驱动方向（单 Hall 模式定方向用） */
static volatile bool s_need_sync;           /* 起转后第一个边沿只做时间同步，不计间隔 */

/* ---- 仅中断内使用 ---- */
static u16 s_dt[EDGES_PER_CYCLE];           /* 最近 EDGES_PER_CYCLE 个边沿间隔（us）环形缓冲 */
static u8  s_dt_idx;                        /* 间隔缓冲写指针 */
static u16 s_t_last;                        /* 上一个边沿的捕获时间戳（us，16 bit） */
static u8  s_prev_lv;                       /* 上一次两路 Hall 电平 */
static s8  s_last_sign;                     /* 上一次有效计数方向（+1 / −1），非法跳变补偿用 */

/* ---- 任务侧（单次运行） ---- */
static u32  s_run_start_ms;                 /* 本次运行起转时刻 */
static u16  s_ch_edges_start[2];            /* 起转时各通道边沿数快照 */
static u16  s_invalid_start;                /* 起转时非法跳变数快照 */

/* ========================================================================== */
/* 内部函数（中断上下文）                                                      */
/* ========================================================================== */

/**
 * @brief      记录一个边沿间隔并更新 Hall 周期（中断上下文）。
 * @details    - 起转后首个边沿只同步时间基准，不计间隔（起转前的静止时间无意义）；
 *             - 距上次边沿 ≥ CFG_HALL_EDGE_TIMEOUT_MS 时，16 bit 时间戳已可能回绕，
 *               间隔按 0xFFFF 饱和处理；
 *             - 周期 = 环形缓冲中最近 EDGES_PER_CYCLE 个间隔之和，可消除两路 Hall
 *               安装相位偏差造成的单个间隔不均。
 * @param[in]  t_us  本边沿捕获时间戳（us，16 bit 回绕）
 */
static void record_interval(u16 t_us)
{
    u32 now = HAL_TICK_GetMs();         /* 当前毫秒时刻，用于超时判断 */
    u16 dt  = (u16)(t_us - s_t_last);   /* 与上一边沿的间隔（16 bit 回绕减法） */
    u32 sum = 0U;                       /* 间隔求和 */
    u8  i;

    if (s_need_sync)
    {
        /* 首个边沿：只建立时间基准 */
        s_need_sync = false;
        s_t_last  = t_us;
        s_ms_last = now;
        return;
    }
    if ((u32)(now - s_ms_last) >= CFG_HALL_EDGE_TIMEOUT_MS)
    {
        dt = 0xFFFFU;                       /* 间隔超过计数器回绕范围：饱和 */
    }
    s_t_last  = t_us;
    s_ms_last = now;

    /* 写入环形缓冲，已采间隔数封顶 255 */
    s_dt[s_dt_idx] = dt;
    s_dt_idx = (u8)((s_dt_idx + 1U) % EDGES_PER_CYCLE);
    if (s_dt_n < 0xFFU) { s_dt_n++; }

    /* 周期 = 最近一个完整 Hall 周期的间隔和 */
    for (i = 0U; i < EDGES_PER_CYCLE; i++)
    {
        sum += s_dt[i];
    }
    s_period_us = sum;
}

/**
 * @brief      Hall 边沿回调：正交解码并更新位置（中断上下文）。
 * @details    双 Hall：查表得到 +1 / −1 / 0 / 非法；非法跳变（丢失中间态）按上次方向补 2；
 *             再按 CFG_HALL_DIR_INVERT 修正方向。
 *             单 Hall：只处理 HALL_01，方向取驱动方向。
 * @param[in]  ch      触发通道（0 = HALL_01，1 = HALL_02）
 * @param[in]  t_us    捕获时间戳（us）
 * @param[in]  levels  两路当前电平（bit0 = HALL_01，bit1 = HALL_02）
 */
static void hall_edge_cb(u8 ch, u16 t_us, u8 levels)
{
    s8 d = 0;   /* 本边沿位置增量 */

    /* 通道边沿统计（Hall 故障判定用） */
    if (ch < 2U) { s_ch_edges[ch]++; }

#if (CFG_HALL_DUAL != 0)
    d = s_qdec[s_prev_lv & 3U][levels & 3U];
    s_prev_lv = (u8)(levels & 3U);
    if (d == 0)
    {
        return;                             /* 电平未变（同一中断已处理过） */
    }
    if (d == 2)
    {
        s_invalid++;
        d = (s8)(2 * s_last_sign);          /* 丢了一个中间态，按原方向补 2 */
    }
    else
    {
        s_last_sign = d;
    }
#if (CFG_HALL_DIR_INVERT != 0)
    d = (s8)(-d);
#endif
#else
    (void)levels;
    /* 单 Hall：只用 HALL_01 计数 */
    if (ch != 0U)
    {
        return;
    }
    d = (s_drive_dir == DIR_OPEN) ? 1 : ((s_drive_dir == DIR_CLOSE) ? -1 : 0);
#endif

    s_pos += d;
    s_edges++;
    record_interval(t_us);
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化 Hall 计数模块。
 * @param[in,out] sys       全局上下文
 * @param[in]     pos_init  位置初值
 */
void HALL_SENSOR_Init(SunroofSystem_t *sys, s32 pos_init)
{
    u8 i;

    /* 中断共享数据初始化（此时中断尚未使能，无需关中断） */
    s_pos = pos_init;
    s_edges = 0U;
    s_period_us = 0U;
    s_dt_n = 0U;
    s_ch_edges[0] = 0U;
    s_ch_edges[1] = 0U;
    s_invalid = 0U;
    s_ms_last = HAL_TICK_GetMs();
    s_drive_dir = DIR_STOP;
    s_need_sync = true;
    for (i = 0U; i < EDGES_PER_CYCLE; i++) { s_dt[i] = 0U; }
    s_dt_idx = 0U;
    s_t_last = 0U;
    s_last_sign = 0;
    /* 读取当前相位作为解码起点 */
    s_prev_lv = (u8)(HAL_HALL_ReadLevels() & 3U);
    s_run_start_ms = s_ms_last;

    /* 对外输出 */
    sys->hall.pos          = pos_init;
    sys->hall.edge_cnt     = 0U;
    sys->hall.period_us    = 0U;
    sys->hall.period_valid = false;
    sys->hall.stalled      = false;
    sys->hall.fault        = false;
    sys->hall.settled      = true;

    /* 最后启动捕获中断 */
    HAL_HALL_Init(hall_edge_cb);
}

/**
 * @brief         电机起转通知：复位本次运行的统计基准。
 * @param[in,out] sys  全局上下文
 * @param[in]     dir  驱动方向
 */
void HALL_SENSOR_OnMotorStart(SunroofSystem_t *sys, motion_dir_t dir)
{
    /* 修改中断共享数据：关中断保护 */
    INT_SYS_DisableIRQGlobal();
    s_drive_dir = dir;
    s_dt_n = 0U;
    s_need_sync = true;
    s_ms_last = HAL_TICK_GetMs();
    s_ch_edges_start[0] = s_ch_edges[0];
    s_ch_edges_start[1] = s_ch_edges[1];
    s_invalid_start = s_invalid;
    s_prev_lv = (u8)(HAL_HALL_ReadLevels() & 3U);   /* 重新同步当前相位 */
    INT_SYS_EnableIRQGlobal();

    s_run_start_ms = HAL_TICK_GetMs();
    /* 预置方向：起转初期若出现非法跳变，按驱动方向补偿 */
    s_last_sign = (dir == DIR_OPEN) ? 1 : -1;
#if (CFG_HALL_DIR_INVERT != 0)
    s_last_sign = (s8)(-s_last_sign);
#endif
    /* 清本次运行的判定结果 */
    sys->hall.stalled      = false;
    sys->hall.fault        = false;
    sys->hall.period_valid = false;
    sys->hall.settled      = false;
}

/**
 * @brief         设置当前位置（原点校正）。
 * @param[in,out] sys  全局上下文
 * @param[in]     pos  新位置
 */
void HALL_SENSOR_SetPos(SunroofSystem_t *sys, s32 pos)
{
    INT_SYS_DisableIRQGlobal();
    s_pos = pos;
    INT_SYS_EnableIRQGlobal();
    sys->hall.pos = pos;
}

/**
 * @brief         Hall 周期任务：同步中断数据并做堵转 / 故障 / 稳定判定。
 * @details       - 运行中：起转 CFG_STALL_START_DELAY_MS 后，CFG_STALL_TIMEOUT_MS 无边沿判堵转；
 *                  双 Hall 时，一路边沿 ≥ CFG_HALL_FAULT_EDGES 而另一路为 0，或非法跳变
 *                  ≥ CFG_HALL_INVALID_MAX，判 Hall 故障；
 *                - 停止时：CFG_POS_SETTLE_MS 无边沿判计数稳定。
 *                堵转 / 故障标志在本次运行内锁存，下次起转时清除。
 * @param[in,out] sys  全局上下文
 */
void HALL_SENSOR_Task(SunroofSystem_t *sys)
{
    s32 pos;                        /* 以下为中断数据快照 */
    u32 edges, period, ms_last;
    u8  dt_n;
    u16 ch0, ch1, inv;
    u32 now = HAL_TICK_GetMs();     /* 当前时刻 */

    /* 关中断一次性拷贝，保证各量一致 */
    INT_SYS_DisableIRQGlobal();
    pos = s_pos; edges = s_edges; period = s_period_us; dt_n = s_dt_n;
    ch0 = s_ch_edges[0]; ch1 = s_ch_edges[1]; inv = s_invalid; ms_last = s_ms_last;
    INT_SYS_EnableIRQGlobal();

    sys->hall.pos          = pos;
    sys->hall.edge_cnt     = edges;
    sys->hall.period_us    = period;
    /* 已采满一个完整周期的间隔，周期值才有效 */
    sys->hall.period_valid = (dt_n >= EDGES_PER_CYCLE);

    if (sys->motor.running)
    {
        /* 堵转：起转延时后，T_Stall 内无边沿 */
        if ((HAL_TICK_ElapsedMs(s_run_start_ms) >= CFG_STALL_START_DELAY_MS) &&
            ((u32)(now - ms_last) >= CFG_STALL_TIMEOUT_MS))
        {
            sys->hall.stalled = true;
        }
#if (CFG_HALL_DUAL != 0)
        /* Hall 故障：一路长期无边沿 / 非法跳变过多 */
        {
            u16 d0 = (u16)(ch0 - s_ch_edges_start[0]);  /* 本次运行 HALL_01 边沿数 */
            u16 d1 = (u16)(ch1 - s_ch_edges_start[1]);  /* 本次运行 HALL_02 边沿数 */
            u16 di = (u16)(inv - s_invalid_start);      /* 本次运行非法跳变数 */
            if (((d0 >= CFG_HALL_FAULT_EDGES) && (d1 == 0U)) ||
                ((d1 >= CFG_HALL_FAULT_EDGES) && (d0 == 0U)) ||
                (di >= CFG_HALL_INVALID_MAX))
            {
                sys->hall.fault = true;
            }
        }
#else
        (void)ch0; (void)ch1; (void)inv;
#endif
        sys->hall.settled = false;
    }
    else
    {
        /* 停止：一段时间无边沿即认为惯性运动结束、计数稳定 */
        sys->hall.settled = ((u32)(now - ms_last) >= CFG_POS_SETTLE_MS);
    }
}

/**
 * @brief   关闭 Hall 捕获（休眠前调用）。
 */
void HALL_SENSOR_Deinit(void)
{
    HAL_HALL_Stop();
}
