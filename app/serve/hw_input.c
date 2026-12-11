/**
 * @file    hw_input.c
 * @brief   服务层：硬线输入采样实现
 *
 * @details 积分消抖：按下加一、松开减一，计满 DEBOUNCE_TICKS 才翻转为"按下"，减到 0
 *          才翻转为"松开"，抗单点毛刺；20ms / 5ms = 4 个采样周期。
 *
 *          按键事件时序示意（T_Long = CFG_KEY_LONG_MS）：
 *            按下 ──► PRESS ──(按住 ≥ T_Long)──► LONG ──► 松开 ──► RELEASE
 *            按下 ──► PRESS ──(按住 < T_Long)───────────► 松开 ──► RELEASE | SHORT
 *            按住 ≥ CFG_KEY_STUCK_MS ──► 判卡死：发 RELEASE，pressed = false，直到真正松开
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hw_input.h"
#include "hal_gpio.h"
#include "cfg_board.h"
#include "cfg_sunroof.h"
#include "pins_driver.h"   /* 【临时调试】直接读 GPIOC */

/* ========================================================================== */
/* 宏定义                                                                      */
/* ========================================================================== */
/** 按键消抖所需采样次数（向上取整） */
#define DEBOUNCE_TICKS  ((CFG_KEY_DEBOUNCE_MS + CFG_TASK_PERIOD_MS - 1U) / CFG_TASK_PERIOD_MS)
/** IGN 滤波所需连续一致采样次数（向上取整） */
#define IGN_TICKS       ((CFG_IGN_FILTER_MS + CFG_TASK_PERIOD_MS - 1U) / CFG_TASK_PERIOD_MS)

/* ========================================================================== */
/* 类型定义                                                                    */
/* ========================================================================== */
/* 单个按键的内部消抖状态 */
typedef struct {
    hal_pin_t pin;          /* 对应逻辑引脚 */
    u8        cnt;          /* 积分计数 0..DEBOUNCE_TICKS */
    bool      stable;       /* 消抖后电平（true = 按下） */
    bool      long_sent;    /* 本次按下已发 LONG */
} key_ch_t;

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static key_ch_t s_key[2];       /* 按键内部状态，下标 KEY_A / KEY_B */
static u8       s_ign_cnt;      /* 与当前 ign_on 不同的连续采样数 */
static bool     s_ign_raw_last; /* 上一次 IGN 原始采样（仅首次建立阶段使用） */

/* ========================================================================== */
/* 【临时调试】按键 A 诊断，定位问题后把 HW_INPUT_DEBUG 改为 0 或删除本段       */
/* ========================================================================== */
#define HW_INPUT_DEBUG  (1)

#if (HW_INPUT_DEBUG != 0)
/* 禁止内联：避免 key_update 被内联成两份导致断点只落在 B 上 */
#if defined(__GNUC__)
#define DBG_NOINLINE    __attribute__((noinline))
#elif defined(__ICCARM__)
#define DBG_NOINLINE    _Pragma("inline=never")
#else
#define DBG_NOINLINE
#endif

/* 调试器 Watch 窗口直接看 g_dbg_key_a（全局、volatile，不会被优化掉） */
typedef struct {
    u32  call_cnt;      /* 按键 A 处理次数（不涨 = 任务没跑到 A） */
    u32  pin;           /* s_key[0].pin，正常应为 4（HPIN_SW_OPEN） */
    u8   pin_lvl_ptc2;  /* 直接读 PTC_2 的电平（与 pin 无关，做对照） */
    u8   pin_lvl_kpin;  /* 按 k->pin 读到的电平 */
    u8   raw;           /* 归一化后的 raw（1 = 按下） */
    u8   cnt_in;        /* 进入时 cnt */
    u8   cnt_out;       /* 积分后 cnt */
    u8   stable;        /* 判定前 stable */
    u32  hit_press;     /* 进入"按下沿"分支次数 */
    u32  hit_release;   /* 进入"松开沿"分支次数 */
    u32  hit_hold;      /* 进入"按住计时"分支次数 */
    u32  cnt_corrupt;   /* cnt 在两次调用之间被外部改写的次数 */
    u32  pin_corrupt;   /* pin 不等于 HPIN_SW_OPEN 的次数 */
    u8   last_cnt;      /* 上次退出时的 cnt（内部比对用） */
    u8   raw_hist;      /* 最近 8 次 raw，bit0 = 最新（全 1 = 稳定按下） */
} dbg_key_t;

volatile dbg_key_t g_dbg_key_a;
#else
#define DBG_NOINLINE
#endif

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      读按键原始状态（已做有效电平归一化）。
 * @param[in]  pin  按键逻辑引脚
 * @return     true = 按下，false = 松开
 */
static bool key_raw(hal_pin_t pin)
{
    bool lvl = HAL_GPIO_Read(pin);      /* 引脚原始电平 */
#if (BOARD_SW_ACTIVE_LEVEL == 0U)
    return !lvl;                        /* 低有效 */
#else
    return lvl;                         /* 高有效 */
#endif
}

/**
 * @brief   读 IGN 原始状态（已做有效电平归一化）。
 * @return  true = IGN-ON，false = IGN-OFF
 */
static bool ign_raw(void)
{
    bool lvl = HAL_GPIO_Read(HPIN_IGN); /* 引脚原始电平 */
#if (BOARD_IGN_ACTIVE_LEVEL == 0U)
    return !lvl;
#else
    return lvl;
#endif
}

/**
 * @brief         单个按键的消抖与事件生成。
 * @details       1. 清本周期事件；
 *                2. 积分消抖：按下 cnt++（封顶），松开 cnt--（到 0 为止）；
 *                3. 根据 cnt 与 stable 判断：按下沿 / 松开沿 / 按住计时；
 *                4. 按住期间产生 LONG 事件、判卡死；
 *                5. 输出 pressed = 消抖后按下且未卡死。
 * @param[in,out] k    按键内部状态
 * @param[out]    out  对外按键状态（sys->input.key[x]）
 */
DBG_NOINLINE
static void key_update(key_ch_t *k, key_state_t *out)
{
    bool raw = key_raw(k->pin);     /* 本次原始采样 */
#if (HW_INPUT_DEBUG != 0)
    bool is_a = (k == &s_key[KEY_A]);   /* 只记录按键 A */
    if (is_a)
    {
        g_dbg_key_a.call_cnt++;
        g_dbg_key_a.pin          = (u32)k->pin;
        g_dbg_key_a.pin_lvl_ptc2 = (u8)(((PINS_DRV_ReadPins(GPIOC) >> 2U) & 1U));
        g_dbg_key_a.pin_lvl_kpin = HAL_GPIO_Read(k->pin) ? 1U : 0U;
        g_dbg_key_a.raw          = raw ? 1U : 0U;
        g_dbg_key_a.raw_hist     = (u8)((g_dbg_key_a.raw_hist << 1U) | (raw ? 1U : 0U));
        g_dbg_key_a.cnt_in       = k->cnt;
        g_dbg_key_a.stable       = k->stable ? 1U : 0U;
        if (k->pin != HPIN_SW_OPEN)
        {
            g_dbg_key_a.pin_corrupt++;
        }
        if ((g_dbg_key_a.call_cnt > 1U) && (k->cnt != g_dbg_key_a.last_cnt))
        {
            g_dbg_key_a.cnt_corrupt++;
        }
    }
#endif

    /* 事件只在产生的周期有效，每周期先清除 */
    out->evt = 0U;

    /* 积分消抖计数 */
    if (raw) { if (k->cnt < DEBOUNCE_TICKS) { k->cnt++; } }
    else if (k->cnt > 0U) { k->cnt--; }
    else { /* 保持 0 */ }
#if (HW_INPUT_DEBUG != 0)
    if (is_a)
    {
        g_dbg_key_a.cnt_out  = k->cnt;
        g_dbg_key_a.last_cnt = k->cnt;
    }
#endif

    if ((k->cnt >= DEBOUNCE_TICKS) && !k->stable)
    {
        /* 按下沿 */
        k->stable       = true;
        k->long_sent    = false;
        out->hold_ms    = 0U;
        out->stuck      = false;
        out->evt       |= KEY_EVT_PRESS;
#if (HW_INPUT_DEBUG != 0)
        if (is_a) { g_dbg_key_a.hit_press++; }
#endif
    }
    else if ((k->cnt == 0U) && k->stable)
    {
        /* 松开沿：未到长按阈值即为短按（卡死的按键不出短按） */
        k->stable = false;
        out->evt |= KEY_EVT_RELEASE;
#if (HW_INPUT_DEBUG != 0)
        if (is_a) { g_dbg_key_a.hit_release++; }
#endif
        if ((out->hold_ms < CFG_KEY_LONG_MS) && !out->stuck)
        {
            out->evt |= KEY_EVT_SHORT;
        }
        out->stuck = false;
    }
    else if (k->stable)
    {
        /* 按住计时（接近上限时停止累加，防止回绕） */
#if (HW_INPUT_DEBUG != 0)
        if (is_a) { g_dbg_key_a.hit_hold++; }
#endif
        if (out->hold_ms < 0xFFFF0000UL)
        {
            out->hold_ms += CFG_TASK_PERIOD_MS;
        }
        if (!out->stuck)
        {
            /* 首次达到长按阈值：发 LONG（每次按下只发一次） */
            if (!k->long_sent && (out->hold_ms >= CFG_KEY_LONG_MS))
            {
                k->long_sent = true;
                out->evt |= KEY_EVT_LONG;
            }
            /* 按住超过卡死阈值 */
            if (out->hold_ms >= CFG_KEY_STUCK_MS)
            {
                out->stuck = true;          /* 卡死：视为松开，直到真正松开 */
                out->evt  |= KEY_EVT_RELEASE;
            }
        }
    }
    else { /* 松开保持 */ }

    /* 对外"按下"状态：卡死的按键视为松开 */
    out->pressed = k->stable && !out->stuck;
}

/**
 * @brief         IGN 滤波更新。
 * @details       分两个阶段：
 *                - 首次建立（ign_valid = false）：原始值连续 IGN_TICKS 次相同后，
 *                  装载为 ign_on 并置 ign_valid = true；
 *                - 已建立：原始值与 ign_on 不同且连续 IGN_TICKS 次，才翻转 ign_on；
 *                  期间任一次相同则计数清零。
 * @param[in,out] sys  全局上下文；写 sys->power.ign_on / ign_valid
 */
static void ign_update(SunroofSystem_t *sys)
{
    bool raw = ign_raw();   /* 本次原始采样 */

    if (!sys->power.ign_valid)
    {
        /* 首次建立：连续 IGN_TICKS 次一致 */
        if (raw == s_ign_raw_last)
        {
            if (++s_ign_cnt >= IGN_TICKS)
            {
                sys->power.ign_on    = raw;
                sys->power.ign_valid = true;
                s_ign_cnt = 0U;
            }
        }
        else
        {
            s_ign_cnt = 0U;
        }
        s_ign_raw_last = raw;
        return;
    }

    /* 已建立：与当前状态不同需连续确认才翻转 */
    if (raw != sys->power.ign_on)
    {
        if (++s_ign_cnt >= IGN_TICKS)
        {
            sys->power.ign_on = raw;
            s_ign_cnt = 0U;
        }
    }
    else
    {
        s_ign_cnt = 0U;
    }
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         初始化输入采样模块。
 * @param[in,out] sys  全局上下文
 */
void HW_INPUT_Init(SunroofSystem_t *sys)
{
    u8 i;

    /* 绑定物理按键 */
    s_key[KEY_A].pin = HPIN_SW_OPEN;
    s_key[KEY_B].pin = HPIN_SW_CLOSE;
    /* 清内部消抖状态与对外按键状态 */
    for (i = 0U; i < 2U; i++)
    {
        s_key[i].cnt = 0U;
        s_key[i].stable = false;
        s_key[i].long_sent = false;
        sys->input.key[i].pressed = false;
        sys->input.key[i].evt     = 0U;
        sys->input.key[i].hold_ms = 0U;
        sys->input.key[i].stuck   = false;
    }
    /* IGN：记录初始原始值，等待滤波建立 */
    s_ign_cnt      = 0U;
    s_ign_raw_last = ign_raw();
    sys->power.ign_valid = false;
    sys->power.ign_on    = false;
}

/**
 * @brief         输入采样周期任务。
 * @param[in,out] sys  全局上下文
 */
void HW_INPUT_Task(SunroofSystem_t *sys)
{
    key_update(&s_key[KEY_A], &sys->input.key[KEY_A]);
    key_update(&s_key[KEY_B], &sys->input.key[KEY_B]);
    ign_update(sys);
}