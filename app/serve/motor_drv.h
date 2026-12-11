/**
 * @file    motor_drv.h
 * @brief   服务层：MPQ6528 H 桥栅极驱动器控制（SR-MOT-001/006, SR-FLT-001/002）
 *
 * @details MPQ6528 每个半桥由 ENx / PWMx 控制：
 *              ENx = 0           → 该半桥上下管全关（高阻）
 *              ENx = 1, PWMx = 1 → 上管导通
 *              ENx = 1, PWMx = 0 → 下管导通
 *          由此得到：
 *              开启：A 相 PWM（ENA=1, PWMA=占空比），B 相下管导通（ENB=1, PWMB=0）
 *              关闭：A 相下管导通，B 相 PWM
 *              刹车：ENA=ENB=1, PWMA=PWMB=0（两下管导通）
 *              滑行：ENA=ENB=0
 *          方向与电机接线对应关系由 CFG_MOTOR_OPEN_IS_A_PWM 选择【待原理图】。
 */
#ifndef MOTOR_DRV_H
#define MOTOR_DRV_H

#include "sunroof_context.h"

/** 桥臂输出模式 */
typedef enum {
    DRV_OUT_COAST = 0,      /**< 高阻 */
    DRV_OUT_BRAKE,          /**< 两下管导通 */
    DRV_OUT_OPEN,           /**< 开启方向驱动 */
    DRV_OUT_CLOSE           /**< 关闭方向驱动 */
} drv_out_t;

/**
 * @brief         初始化驱动：启动 PWM、nSLEEP = 0、桥臂高阻（安全态）。
 * @param[in,out] sys  全局上下文；写 sys->drv
 */
void  MOTOR_DRV_Init(SunroofSystem_t *sys);

/**
 * @brief         nSLEEP 拉高，CFG_DRV_WAKE_MS 后 sys->drv.ready = true（SR-PWR-101 / SR-MOT-006）。
 * @param[in,out] sys  全局上下文
 * @note          仅在休眠态且未锁定时有效，其它状态调用直接返回。
 */
void  MOTOR_DRV_Wake(SunroofSystem_t *sys);

/**
 * @brief         先关 ENA/ENB、PWM 清零，再 nSLEEP = 0（SR-MOT-006 / SR-PWR-102）。
 * @param[in,out] sys  全局上下文
 * @note          锁定状态保持锁定（直到软复位）。
 */
void  MOTOR_DRV_Sleep(SunroofSystem_t *sys);

/**
 * @brief         下发桥臂输出。未就绪、故障或锁定时强制高阻并返回 RET_STATE。
 * @param[in,out] sys      全局上下文；写 sys->drv.duty_pm
 * @param[in]     out      输出模式
 * @param[in]     duty_pm  占空比（千分比），仅 OPEN/CLOSE 有效
 * @retval        RET_OK     已下发（或请求的就是高阻）
 * @retval        RET_STATE  驱动未就绪 / 故障，已强制高阻
 */
ret_t MOTOR_DRV_SetOutput(SunroofSystem_t *sys, drv_out_t out, u16 duty_pm);

/**
 * @brief         1ms 快任务：唤醒计时、nFAULT 滤波、故障复位重试。
 * @param[in,out] sys  全局上下文
 */
void  MOTOR_DRV_FastTask(SunroofSystem_t *sys);

#endif /* MOTOR_DRV_H */
