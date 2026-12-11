/**
 * @file    sys_mgr.c
 * @brief   应用层：系统管理实现
 *
 * @details 任务表（按数据依赖顺序登记）：
 *            周期  任务             说明                                 写入
 *            1ms   motor_drv_fast   nFAULT 滤波 / 唤醒计时 / 故障重试    sys->drv
 *            5ms   hw_input         按键消抖与事件、IGN 滤波             sys->input, power.ign_*
 *            5ms   vbat_sense       电源电压采样与判定                   power.vbat_* / volt_*
 *            5ms   hall_sensor      位置 / 周期 / 堵转 / Hall 故障       sys->hall
 *            5ms   pwr_mgr          唤醒 / 休眠状态机                    power.mode
 *            5ms   anti_pinch       防夹判定                             sys->ap
 *            5ms   motion_ctrl      运动管理（按键、到位、学习、安全）   sys->motion, motor.request
 *            5ms   motor_ctrl       电机状态机（软起、刹车、换向）       sys->motor
 *            5ms   pos_learn        位置保存、区间、超程学习             sys->learn
 *            5ms   sys_mgr_task     节拍、热保护                         system, fault.thermal
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "sys_mgr.h"
#include "task_sched.h"
#include "hal_tick.h"
#include "hal_gpio.h"
#include "hw_input.h"
#include "vbat_sense.h"
#include "hall_sensor.h"
#include "motor_drv.h"
#include "pwr_mgr.h"
#include "anti_pinch.h"
#include "motion_ctrl.h"
#include "motor_ctrl.h"
#include "pos_learn.h"
#include "cfg_sunroof.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
/** 全局上下文指针（SYS_MGR_Init 保存，SYS_MGR_Run 使用） */
static SunroofSystem_t *s_sys;

/* ---- 软件热保护模型（SR-FLT-006）：运行累加、停机 1:1 散热，超限禁止运动 ---- */
static bool s_therm_trip;       /* 热保护已触发（冷却中） */
static u32  s_run_acc;          /* 等效累计运行时间（ms），运行时增加，停机时等速减少 */
static u32  s_t_ref;            /* 上次更新模型的时刻（ms） */
static u32  s_t_trip;           /* 热保护触发时刻（ms） */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief         更新软件热保护模型（SR-FLT-006）。
 * @details       简化的电机温升模型：
 *                - 未触发时：电机运行则累计时间增加 dt，停机则按 1:1 减少（不低于 0）；
 *                  累计达到 CFG_THERMAL_RUN_LIMIT_MS 时触发热保护；
 *                - 已触发时：从触发时刻起等待 CFG_THERMAL_RECOVER_MS 后自动恢复并清零累计。
 *                触发 / 恢复结果写入 sys->fault.thermal，由 motion_ctrl 据此禁止运动。
 * @param[in,out] sys  全局上下文
 */
static void thermal_update(SunroofSystem_t *sys)
{
    u32 now = HAL_TICK_GetMs();         /* 当前时刻 */
    u32 dt  = (u32)(now - s_t_ref);     /* 距上次更新的时间增量 */
    s_t_ref = now;

    if (!s_therm_trip)
    {
        if (sys->motor.running)
        {
            /* 运行：累加发热时间 */
            s_run_acc += dt;
            if (s_run_acc >= CFG_THERMAL_RUN_LIMIT_MS)
            {
                /* 超限：触发热保护 */
                s_therm_trip = true;
                s_t_trip = now;
                sys->fault.thermal = true;
            }
        }
        else
        {
            /* 停机：按 1:1 散热，防止下溢 */
            s_run_acc = (s_run_acc > dt) ? (s_run_acc - dt) : 0U;
        }
    }
    else if (HAL_TICK_ElapsedMs(s_t_trip) >= CFG_THERMAL_RECOVER_MS)
    {
        /* 冷却时间已满：解除热保护 */
        s_therm_trip = false;
        s_run_acc = 0U;
        sys->fault.thermal = false;
    }
    else { /* 冷却中 */ }
}

/**
 * @brief         系统管理周期任务（5 ms）。
 * @details       更新系统运行时长并推进热保护模型。
 * @param[in,out] sys  全局上下文
 */
static void sys_mgr_task(SunroofSystem_t *sys)
{
    sys->system.uptime_ms = HAL_TICK_GetMs();
    thermal_update(sys);
}

/**
 * 任务表：顺序即同一轮内的执行顺序，必须满足"先采集、再判定、后执行"的数据依赖。
 * 每项：{ 任务函数, 周期(ms), 调试名 }
 */
static const task_desc_t s_tasks[] = {
    { MOTOR_DRV_FastTask, CFG_TASK_FAST_MS,   "drv_fast"   },
    { HW_INPUT_Task,      CFG_TASK_PERIOD_MS, "hw_input"   },
    { VBAT_SENSE_Task,    CFG_TASK_PERIOD_MS, "vbat"       },
    { HALL_SENSOR_Task,   CFG_TASK_PERIOD_MS, "hall"       },
    { PWR_MGR_Task,       CFG_TASK_PERIOD_MS, "pwr"        },
    { AP_Task,            CFG_TASK_PERIOD_MS, "anti_pinch" },
    { MOTION_CTRL_Task,   CFG_TASK_PERIOD_MS, "motion"     },
    { MOTOR_CTRL_Task,    CFG_TASK_PERIOD_MS, "motor"      },
    { POS_LEARN_Task,     CFG_TASK_PERIOD_MS, "pos_learn"  },
    { sys_mgr_task,       CFG_TASK_PERIOD_MS, "sys"        },
};

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief         应用总初始化。
 * @param[in,out] sys  全局上下文指针
 * @note          各模块初始化顺序有依赖关系，调整前请确认：
 *                - HAL_TICK 必须最先（其它模块记录时刻）；
 *                - MOTOR_DRV 必须早于输入，保证功率级第一时间处于安全态；
 *                - POS_LEARN 负责读 NVM 并用读到的位置初始化 hall_sensor。
 */
void SYS_MGR_Init(SunroofSystem_t *sys)
{
    s_sys = sys;

    /* 公共层 */
    Context_Init(sys);

    /* HAL 层：时基先起（后续模块依赖毫秒计数），再写引脚初值 */
    HAL_TICK_Init();
    HAL_GPIO_Init();

    /* 服务层：功率级先置安全态（nSLEEP=0、桥臂高阻），再输入 */
    MOTOR_DRV_Init(sys);
    HW_INPUT_Init(sys);
    VBAT_SENSE_Init(sys);

    /* 应用层：pos_learn 读 NVM 并初始化 hall_sensor（位置初值来自 NVM） */
    POS_LEARN_Init(sys);
    AP_Init(sys);
    MOTOR_CTRL_Init(sys);
    MOTION_CTRL_Init(sys);
    PWR_MGR_Init(sys);

    /* 热保护模型清零 */
    s_therm_trip = false;
    s_run_acc    = 0U;
    s_t_ref      = HAL_TICK_GetMs();
    s_t_trip     = 0U;

    /* 标记初始化完成（pwr_mgr 据此离开 PWR_INIT），最后登记任务表 */
    sys->system.init_done = true;
    TASK_SCHED_Init(s_tasks, (u8)(sizeof(s_tasks) / sizeof(s_tasks[0])));
}

/**
 * @brief   主循环入口：分发到期任务。
 */
void SYS_MGR_Run(void)
{
    TASK_SCHED_Run(s_sys);
}
