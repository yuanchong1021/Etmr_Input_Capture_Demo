/**
 * @file    cfg_board.h
 * @brief   板级资源映射（公共层配置，唯一硬件常量来源）
 *
 * 硬件: YTM32B1LE15H0MFMR + MPS MPQ6528 H 桥栅极驱动 + 外置 4×N-MOSFET
 * 电源: 整车 24V 常电（KL30）供电，IGN 为唤醒/休眠控制输入
 *
 * 引脚依据 board 工程 pin_mux.c 中的网络名（原理图未随本版提供），
 * 凡是需要原理图确认的参数都标注【待原理图】，改板时只改本文件。
 *
 *   网络名        引脚    功能                 方向
 *   SW_OPEN       PTC_2   按键 A（开启方向）   输入
 *   SW_CLOSE      PTC_3   按键 B（关闭方向）   输入
 *   IGN           PTD_5   IGN 唤醒输入         输入（休眠时配置为中断唤醒）
 *   24V_AD        PTB_0   ADC0_SE4 电源电压    模拟
 *   PWMA          PTB_4   MPWM0_CH4            输出
 *   PWMB          PTB_5   MPWM0_CH5            输出
 *   ENA           PTA_2   MPQ6528 ENA          输出
 *   ENB           PTA_3   MPQ6528 ENB          输出
 *   N_SLEEP       PTB_3   MPQ6528 nSLEEP       输出
 *   N_FAULT       PTB_2   MPQ6528 nFAULT       输入（开漏，低=故障）
 *   HALL_01       PTA_0   eTMR0_CH0 输入捕获   输入
 *   HALL_02       PTA_1   eTMR0_CH1 输入捕获   输入
 *
 *
 * 温度采集、电流采集本版不实现（硬件预留，软件不配置相应引脚）。
 *
 * @note    本文件只放"与电路板有关"的常量；与整车标定有关的参数放在 cfg_sunroof.h。
 *          本文件中的通道号、实例号必须与 SDK 配置文件（*_config.c、pin_mux.c）保持一致。
 */
#ifndef CFG_BOARD_H
#define CFG_BOARD_H

#include "device_registers.h"

/* ========================================================================== */
/* 外设实例                                                                    */
/* ========================================================================== */
#define BOARD_LPTMR_INSTANCE        (0U)        /**< 系统 1 ms 时基                */
#define BOARD_ADC_INSTANCE          (0U)        /**< ADC0：电源电压               */
#define BOARD_FLASH_INSTANCE        (0U)        /**< EFM：D-Flash 存学习数据       */
#define BOARD_ETMR_INSTANCE         (0U)        /**< eTMR0：Hall 输入捕获          */
#define BOARD_MPWM_INSTANCE         (0U)        /**< MPWM0：H 桥 PWM               */

/* LPTMR: FIRC 48MHz / 预分频 2 = 24MHz，比较值 23999 → 1 ms（见 lptmr_config.c） */
#define BOARD_TICK_PERIOD_US        (1000U)     /**< 系统时基周期（us），仅作说明，修改需同步 lptmr_config.c */

/* ========================================================================== */
/* PWM（MPWM0，见 mpwm_config.c，两边必须一致）                                */
/* ========================================================================== */
#define BOARD_PWM_CH_A              (4U)        /**< PWMA = MPWM0_CH4 (PTB_4)     */
#define BOARD_PWM_CH_B              (5U)        /**< PWMB = MPWM0_CH5 (PTB_5)     */
#define BOARD_PWM_FREQ_HZ           (20000U)    /**< SR-MOT-002：≥20kHz           */
#define BOARD_PWM_DUTY_FULL_CODE    (0x8000U)   /**< SDK 占空比 100% 码值         */

/* ========================================================================== */
/* Hall（eTMR0 输入捕获，见 etmr_config.c）                                    */
/* ========================================================================== */
#define BOARD_HALL_CH_1             (0U)        /**< HALL_01 = eTMR0_CH0 (PTA_0)  */
#define BOARD_HALL_CH_2             (1U)        /**< HALL_02 = eTMR0_CH1 (PTA_1)  */
#define BOARD_HALL_IRQ              eTMR0_CH_0_7_IRQn   /**< Hall 捕获通道共用中断号（CH0~CH7） */
/** eTMR0 计数时钟：eTMR0_CLK = FIRC/3 = 16MHz，预分频 16 → 1MHz，1 tick = 1us */
#define BOARD_HALL_TIMER_TICK_US    (1U)

/* ========================================================================== */
/* 逻辑引脚物理映射表（供 hal_gpio.c 建表，顺序须与 hal_pin_t 完全一致）         */
/*   每行: { GPIO_Type*, 引脚号, 是否输出, 输出初值 }                           */
/*   引脚方向/复用以 pin_mux.c 为准，两边必须一致。                             */
/* ========================================================================== */
#define BOARD_GPIO_PIN_TABLE                                                     \
    /* HPIN_DRV_NSLEEP : PTB_3 → MPQ6528 nSLEEP，初值低 = 芯片睡眠 */             \
    { GPIOB, 3U, true,  false },                                                 \
    /* HPIN_DRV_ENA    : PTA_2 → MPQ6528 ENA，初值低 = A 半桥高阻 */              \
    { GPIOA, 2U, true,  false },                                                 \
    /* HPIN_DRV_ENB    : PTA_3 → MPQ6528 ENB，初值低 = B 半桥高阻 */              \
    { GPIOA, 3U, true,  false },                                                 \
    /* HPIN_DRV_NFAULT : PTB_2 ← MPQ6528 nFAULT（开漏，低 = 故障）*/              \
    { GPIOB, 2U, false, false },                                                 \
    /* HPIN_SW_OPEN    : PTC_2 ← 按键 A */                                        \
    { GPIOC, 2U, false, false },                                                 \
    /* HPIN_SW_CLOSE   : PTC_3 ← 按键 B */                                        \
    { GPIOC, 3U, false, false },                                                 \
    /* HPIN_IGN        : PTD_5 ← IGN */                                           \
    { GPIOD, 5U, false, false },                                                 \
    /* HPIN_HALL_1     : PTA_0 ← HALL_01（复用为 eTMR0_CH0，仅回读电平用）*/      \
    { GPIOA, 0U, false, false },                                                 \
    /* HPIN_HALL_2     : PTA_1 ← HALL_02（复用为 eTMR0_CH1，仅回读电平用）*/      \
    { GPIOA, 1U, false, false }

/* IGN 唤醒中断（hal_pwr 休眠时使用，须与引脚表中 HPIN_IGN 的物理引脚一致） */
#define BOARD_IGN_PORT              GPIOD       /**< IGN 所在 GPIO 端口 */
#define BOARD_IGN_PIN               (5U)        /**< IGN 端口内引脚号（PTD_5） */
#define BOARD_IGN_IRQ               GPIOD_IRQn  /**< IGN 端口中断号 */

/* ========================================================================== */
/* 输入有效电平【待原理图】                                                     */
/* ========================================================================== */
/** 按键有效电平：0 = 低有效（按下接地）, 1 = 高有效。【待原理图】 */
#define BOARD_SW_ACTIVE_LEVEL       (0U)
/** IGN 有效电平：1 = IGN-ON 时引脚为高（分压直入）, 0 = 经三极管反相。【待原理图】 */
#define BOARD_IGN_ACTIVE_LEVEL      (0U)

/* ========================================================================== */
/* 电源电压采样（SR-PWR-005）                                                  */
/* ========================================================================== */
/**
 * 分压比 Vadc / Vbat = 20 / 150（需求文档 SR-PWR-005 给出）。
 * 【待原理图 / 重要】按 5V 参考计算，ADC 满量程对应 Vbat = 5000 × 150 / 20 ≈ 25.15V，
 * 低于过压阈值 36V，过压判定在该分压比下无法实现；且 24V 额定点已接近满量程。
 * 请硬件确认分压比；如 R_top/R_bottom 定义不同，只需改下面两个宏。
 */
#define BOARD_VBAT_DIV_NUM          (20U)       /**< 分压比分子                   */
#define BOARD_VBAT_DIV_DEN          (150U)      /**< 分压比分母                   */
#define BOARD_VBAT_DIODE_MV         (0U)        /**< 采样点前防反二极管压降补偿【待原理图】 */
#define BOARD_ADC_VREF_MV           (5000U)     /**< ADC 参考电压（VDD=5V）【待原理图】 */
#define BOARD_ADC_FULL_SCALE        (4095U)     /**< 12 bit                       */
#define BOARD_ADC_SAT_RAW           (4080U)     /**< 原始值 ≥ 此值视为饱和（超量程） */

/* ========================================================================== */
/* 低功耗                                                                      */
/* ========================================================================== */
/**
 * 休眠方式：0 = Sleep（WFI，内核停钟，外设已软件关闭，任意已使能中断可唤醒，可靠）
 *           1 = DeepSleep（SLEEPDEEP + WFI，电流更低；FIRC 在 DeepSleep 下关闭，
 *               GPIO 中断能否唤醒需台架验证，验证通过后再改为 1）
 * 常电供电下若唤醒失败只能断电恢复，故默认 0。休眠电流指标确定后再评估（SR-PWR-105）。
 */
#define BOARD_SLEEP_DEEP            (0U)

#endif /* CFG_BOARD_H */
