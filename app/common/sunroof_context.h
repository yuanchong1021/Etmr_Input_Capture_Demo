/**
 * @file    sunroof_context.h
 * @brief   全局上下文 SunroofSystem_t —— 全系统唯一共享状态（公共层）
 *
 * @details 沿用参考工程（hal.zip）的架构：各层模块通过读写这张结构交换数据，
 *          不互相直接取值。数据流向（谁写、谁读）见各字段注释：
 *
 *            服务层写入：input（hw_input）、hall（hall_sensor）、power.vbat*（vbat_sense）、
 *                        drv（motor_drv）
 *            应用层写入：power.mode（pwr_mgr）、motion（motion_ctrl）、motor（motor_ctrl）、
 *                        learn（pos_learn）、ap（anti_pinch）、fault.thermal（sys_mgr）
 *
 *          单核裸机、协作式调度，同一字段只有一个写者，故不加锁；
 *          中断只写各服务模块内部的 volatile 变量，由任务拷贝到本结构。
 *
 *          全系统唯一实例 g_sys 定义在 main.c（static），经 SYS_MGR_Init 下传指针。
 *
 * @note    位置相关字段（pos、n_full、soft_close 等）单位均为 Hall 计数，
 *          定义见 cfg_sunroof.h 文件头说明。
 */
#ifndef SUNROOF_CONTEXT_H
#define SUNROOF_CONTEXT_H

#include "types.h"

/* ========================================================================== */
/* 公共枚举                                                                    */
/* ========================================================================== */
/** 运动方向（全系统统一） */
typedef enum {
    DIR_STOP = 0,               /**< 停止 / 无方向 */
    DIR_OPEN,                   /**< 开启方向（Hall 计数增加） */
    DIR_CLOSE                   /**< 关闭方向（Hall 计数减小） */
} motion_dir_t;

/** 电源模式（pwr_mgr） */
typedef enum {
    PWR_INIT = 0,               /**< 上电初始化，等待 IGN 滤波结果 */
    PWR_WAKEUP,                 /**< IGN-ON：唤醒 MPQ6528，等待 ≥3ms */
    PWR_ACTIVE,                 /**< 正常工作 */
    PWR_PRE_SLEEP,              /**< IGN-OFF：自动关闭天窗（或停机）、等计数稳定、保存数据 */
    PWR_SLEEP                   /**< 休眠（实际在 HAL_PWR 内停住，唤醒即软复位） */
} power_mode_t;

/** 电源电压状态（vbat_sense） */
typedef enum {
    VOLT_NORMAL = 0,            /**< 电压正常 */
    VOLT_UNDER,                 /**< 欠压 < 18V */
    VOLT_OVER,                  /**< 过压 > 36V */
    VOLT_INVALID                /**< ADC 读失败 */
} volt_state_t;

/** 学习状态（pos_learn） */
typedef enum {
    LRN_UNLEARNED = 0,          /**< 未学习：原点未知，仅点动；关闭堵转即完成学习 */
    LRN_LEARNED,                /**< 已学习，位置可信 */
    LRN_POS_UNTRUSTED           /**< 行程参数有效但当前位置不可信（异常复位/Hall 故障） */
} learn_status_t;

/** 位置区间（以软挡点与起翘位置划分，仅 LRN_LEARNED 有效） */
typedef enum {
    ZONE_UNKNOWN = 0,           /**< 未知（未学习或位置不可信） */
    ZONE_CLOSED,                /**< 全关（≤ 全关软挡点 + 容差） */
    ZONE_CLOSED_TILT,           /**< 全关 ~ 起翘之间 */
    ZONE_TILT,                  /**< 起翘位置（± 容差） */
    ZONE_TILT_OPEN,             /**< 起翘 ~ 全开之间 */
    ZONE_OPEN                   /**< 全开（≥ 全开软挡点 − 容差） */
} pos_zone_t;

/** 运动管理模式（motion_ctrl） */
typedef enum {
    MOT_IDLE = 0,               /**< 空闲（无运动任务） */
    MOT_AUTO,                   /**< 一键到位（自动运动到目标） */
    MOT_JOG,                    /**< 点动（按住走，松开停） */
    MOT_RELEARN_CLOSE,          /**< 重新学习：忽略软挡点关闭到机械挡点 */
    MOT_AP_REVERSE              /**< 防夹反转：等待 T_Rev 后开启到全开 */
} motion_mode_t;

/** 电机状态机（motor_ctrl） */
typedef enum {
    MFSM_IDLE = 0,              /**< 停止，桥臂高阻 */
    MFSM_STARTING,              /**< 软起斜坡 */
    MFSM_RUNNING,               /**< 运行 */
    MFSM_BRAKING,               /**< 刹车（两下管导通），之后回 IDLE */
    MFSM_FAULT                  /**< 驱动故障，桥臂高阻 */
} motor_fsm_t;

/** 停机原因 */
typedef enum {
    STOPR_NONE = 0,             /**< 无（未停机 / 上电初值） */
    STOPR_REQUEST,              /**< 正常停止（到位 / 松键 / 按键停止） */
    STOPR_STALL,                /**< 堵转 */
    STOPR_TIMEOUT,              /**< 单次运行超时 */
    STOPR_DRVFAULT,             /**< nFAULT */
    STOPR_THERMAL,              /**< 热保护 */
    STOPR_VOLTAGE,              /**< 电压异常 */
    STOPR_HALL,                 /**< Hall 故障 */
    STOPR_PINCH,                /**< 防夹 */
    STOPR_POWER                 /**< IGN-OFF */
} stop_reason_t;

/* ========================================================================== */
/* 子结构                                                                      */
/* ========================================================================== */
/** 系统运行态（sys_mgr 写） */
typedef struct {
    bool init_done;             /**< 初始化完成 */
    u32  uptime_ms;             /**< 运行时长 */
} sys_state_t;

/** 电源（mode: pwr_mgr；ign_x: hw_input；vbat_x / volt_x: vbat_sense） */
typedef struct {
    power_mode_t mode;          /**< 电源模式（pwr_mgr 写） */
    bool         ign_valid;     /**< IGN 滤波结果已建立 */
    bool         ign_on;        /**< 滤波后 IGN 状态 */
    u16          vbat_mv;       /**< 滤波后电源电压 */
    bool         vbat_sat;      /**< 采样超量程 */
    volt_state_t volt_state;    /**< 电压状态（经时间确认后的结果） */
    bool         volt_ok;       /**< 电压在允许范围内（含回差） */
    bool         vstep;         /**< 近 50ms 内出现电压阶跃（防夹补偿用） */
    u32          t_ign_off_ms;  /**< IGN-OFF（滤波后）时刻（pwr_mgr 写） */
} power_state_t;

/* -------------------------------------------------------------------------- */
/* 按键事件位（单周期有效，hw_input 每周期清除后重新生成）                     */
/* -------------------------------------------------------------------------- */
#define KEY_EVT_PRESS       (0x01U)  /**< 消抖后按下 */
#define KEY_EVT_RELEASE     (0x02U)  /**< 消抖后松开 */
#define KEY_EVT_SHORT       (0x04U)  /**< 松开且按下时长 < T_Long */
#define KEY_EVT_LONG        (0x08U)  /**< 按住时长首次达到 T_Long */

/** 单个按键状态 */
typedef struct {
    bool pressed;               /**< 消抖后按下（卡死时为 false） */
    u8   evt;                   /**< KEY_EVT_* */
    u32  hold_ms;               /**< 本次按下持续时间 */
    bool stuck;                 /**< 卡死 */
} key_state_t;

/* 按键下标（input_state_t.key[] 的索引） */
#define KEY_A   (0U)            /**< 按键 A：开启方向 */
#define KEY_B   (1U)            /**< 按键 B：关闭方向 */

/** 硬线输入（hw_input 写） */
typedef struct {
    key_state_t key[2];         /**< 两个按键状态，下标 KEY_A / KEY_B */
} input_state_t;

/** Hall（hall_sensor 写） */
typedef struct {
    s32  pos;                   /**< 当前 Hall 计数（原点 = 0，开启方向增加） */
    u32  edge_cnt;              /**< 累计边沿数（判断是否有新数据） */
    u32  period_us;             /**< 最近一个 Hall 周期（4 个边沿间隔之和），us */
    bool period_valid;          /**< 本次运行已采到完整周期 */
    bool stalled;               /**< 运行中 T_Stall 无脉冲 */
    bool fault;                 /**< Hall 故障（单路失效 / 非法跳变） */
    bool settled;               /**< 已 CFG_POS_SETTLE_MS 无边沿（计数稳定） */
} hall_state_t;

/** MPQ6528 驱动（motor_drv 写） */
typedef struct {
    bool awake;                 /**< nSLEEP = 1 */
    bool ready;                 /**< 唤醒等待满，可驱动 */
    bool fault;                 /**< nFAULT 有效（滤波后）或恢复中 */
    bool locked;                /**< 重试超限，锁定到下次 IGN 循环 */
    u8   retry_cnt;             /**< 本 IGN 循环内已执行的故障复位重试次数 */
    u16  duty_pm;               /**< 当前下发占空比（千分比） */
} drv_state_t;

/** 电机运行（request: motion_ctrl；其余 motor_ctrl） */
typedef struct {
    motion_dir_t  request;      /**< 运动管理层请求方向 */
    motion_dir_t  actual;       /**< 实际驱动方向 */
    motion_dir_t  last_dir;     /**< 最近一次运行方向 */
    motor_fsm_t   fsm;          /**< 电机状态机当前状态 */
    stop_reason_t stop_reason;  /**< 最近一次停机原因 */
    bool          running;      /**< STARTING / RUNNING */
    u32           runtime_ms;   /**< 本次运行时长 */
    u32           t_stop_ms;    /**< 最近一次停机时刻 */
    u32           max_runtime_ms; /**< 本次运行超时上限（由 motion_ctrl 设定） */
} motor_runtime_t;

/** 学习 / 位置（pos_learn 写） */
typedef struct {
    learn_status_t status;      /**< 学习状态 */
    bool           relearn;     /**< 正在重新学习流程中（SR-LRN-204：按未学习处理） */
    s32            n_full;      /**< 全开位置（= CFG_POS_N_OPEN，宏标定） */
    s32            soft_close;  /**< 全关软挡点 */
    s32            soft_open;   /**< 全开软挡点 */
    s32            n_tilt;      /**< 起翘位置 */
    pos_zone_t     zone;        /**< 当前位置所在区间 */
    u16            t_full_ms;   /**< 全行程用时（= CFG_POS_T_FULL_MS，宏标定） */
    u16            ovr_open;    /**< 开启方向惯性超程估计 */
    u16            ovr_close;   /**< 关闭方向惯性超程估计 */
    u16            ap_seed_us;  /**< 防夹学习基准（归一化 Hall 周期） */
} learn_state_t;

/** 防夹（anti_pinch 写） */
typedef struct {
    bool active;                /**< 本次关闭运动启用防夹 */
    bool armed;                 /**< 已过屏蔽期且在非屏蔽区，正在判定 */
    bool triggered;             /**< 检测到夹持（由 motion_ctrl 处理后清除） */
    u32  base;                  /**< 自适应基准（归一化周期） */
    u32  fast;                  /**< 快速滤波值 */
    u32  acc;                   /**< 偏差积分 */
    u16  excess_pm;             /**< 当前偏差（‰） */
} ap_state_t;

/** 运动管理（motion_ctrl 写） */
typedef struct {
    motion_mode_t mode;         /**< 当前运动模式 */
    motion_dir_t  dir;          /**< 当前运动方向 */
    s32           target;       /**< AUTO 模式目标位置 */
    bool          key_lock;     /**< 等待两键全部松开后才响应新操作 */
    bool          inhibit;      /**< 当前禁止运动（电压/故障/IGN 等） */
    bool          ignoff_wait;  /**< IGN-OFF 后延时等待自动关闭中（pwr_mgr 据此禁止休眠） */
} motion_state_t;

/** 故障汇总 */
typedef struct {
    bool thermal;               /**< 热保护（sys_mgr 写） */
    bool hall;                  /**< Hall 故障（motion_ctrl 从 hall.fault 同步并锁存到停机） */
    bool nvm;                   /**< NVM 读写失败（pos_learn 写） */
} fault_state_t;

/* ========================================================================== */
/* 全局上下文                                                                  */
/* ========================================================================== */
/** 全系统共享上下文（唯一实例 g_sys 位于 main.c） */
typedef struct SunroofSystem {
    sys_state_t     system;     /**< 系统运行态 */
    power_state_t   power;      /**< 电源 / IGN / 电压 */
    input_state_t   input;      /**< 按键输入 */
    hall_state_t    hall;       /**< Hall 位置与周期 */
    drv_state_t     drv;        /**< MPQ6528 驱动状态 */
    motor_runtime_t motor;      /**< 电机运行状态 */
    learn_state_t   learn;      /**< 学习与位置参数 */
    ap_state_t      ap;         /**< 防夹判定状态 */
    motion_state_t  motion;     /**< 运动管理状态 */
    fault_state_t   fault;      /**< 故障汇总 */
} SunroofSystem_t;

/**
 * @brief         清零并设好初值（上电最先调用）。
 * @param[in,out] sys  全局上下文指针，不可为 NULL
 */
void Context_Init(SunroofSystem_t *sys);

#endif /* SUNROOF_CONTEXT_H */