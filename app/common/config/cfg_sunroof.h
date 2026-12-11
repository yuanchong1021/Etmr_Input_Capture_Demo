/**
 * @file    cfg_sunroof.h
 * @brief   天窗控制应用可调参数（时间、阈值、策略）
 *
 * 取值依据：《天窗电机控制器 软件需求规格说明书 V0.1》。
 * 需求中标【待确认】的参数这里先给参考值，并在注释中注明需求编号，
 * 实车标定后只改本文件。
 *
 * Hall 计数单位约定：
 *   双 Hall 正交解码，两路 Hall 的每个边沿计 1 个计数（4 计数 / Hall 周期）。
 *   全文所有位置、行程参数均以此为单位。
 *
 * 时间类参数单位为 ms，按任务周期（CFG_TASK_PERIOD_MS）向上取整换算为节拍数；
 * 比值类参数单位为千分比（‰）。
 */
#ifndef CFG_SUNROOF_H
#define CFG_SUNROOF_H

/* ========================================================================== */
/* 任务周期                                                                    */
/* ========================================================================== */
#define CFG_TASK_FAST_MS            (1U)        /**< 快任务：nFAULT 监视、驱动唤醒 */
#define CFG_TASK_PERIOD_MS          (5U)        /**< 主控制任务周期              */

/* ========================================================================== */
/* 按键（SR-KEY-0xx）                                                          */
/* ========================================================================== */
#define CFG_KEY_DEBOUNCE_MS         (20U)       /**< SR-KEY-002 消抖 20ms【待确认】 */
#define CFG_KEY_LONG_MS             (500U)      /**< SR-KEY-003 T_Long 500ms【待确认】 */
#define CFG_KEY_RELEARN_MS          (7000U)     /**< SR-KEY-204 重新学习：全关软挡点处只按住 B 累计 7s（到达全关软挡点停机后，从再次按下 B 起计） */
/**
 * 标定循环：重新学习（7s）完成后 B 仍不松开，按下起累计满此时间（含前 7s）→ 再次关闭撞全关机械挡点停止；
 * 随后点按 A，天窗自动运行到标定全开位置（CFG_POS_N_OPEN），再自动运行到全关
 */
#define CFG_KEY_LEARN_CYCLE_MS      (20000U)
#define CFG_CAL_OPEN_DWELL_MS       (500U)      /**< 标定循环：到达全开位置后停留多久再自动全关（让计数稳定、提前量自学习） */
#define CFG_KEY_STUCK_MS            (60000U)    /**< 持续按下超时判卡死，忽略到松开 */

/* ========================================================================== */
/* 电源（SR-PWR-0xx）                                                          */
/* ========================================================================== */
#define CFG_VBAT_UV_MV              (18000U)    /**< SR-PWR-001 下限 18V          */
#define CFG_VBAT_OV_MV              (36000U)    /**< SR-PWR-001 上限 36V          */
#define CFG_VBAT_HYST_MV            (500U)      /**< SR-PWR-003 回差 0.5V【待确认】 */
#define CFG_VBAT_FILTER_MS          (50U)       /**< SR-PWR-002 异常确认 50ms【待确认】 */
#define CFG_VBAT_IIR_SHIFT          (2U)        /**< 一阶滤波系数 1/4（5ms 周期 ≈ 20ms 时间常数） */
#define CFG_VBAT_ADC_ERR_MAX        (10U)       /**< 连续 ADC 读失败次数上限 → 电压无效 */
/** 采样饱和（超量程）是否按过压处理：0 = 否（分压比不足以测到 36V 时必须为 0） */
#define CFG_VBAT_SAT_AS_OV          (0U)

#define CFG_IGN_FILTER_MS           (20U)       /**< SR-PWR-101 IGN 滤波 20ms【待确认】 */
/**
 * SR-PWR-103 IGN-OFF 自动关闭：1 = IGN 由 ON 变 OFF 时，若已学习且位置可信、不在全关，
 * 则自动关闭到全关软挡点（带防夹）后再休眠；0 = 立即停止并休眠
 */
#define CFG_IGNOFF_AUTO_CLOSE       (1U)
/** IGN-OFF 后等待多久再开始自动关闭（等待期间不休眠、不运动；0 = 立即关闭） */
#define CFG_IGNOFF_CLOSE_DELAY_MS   (4000U)
/** IGN-OFF 自动关闭（含防夹反转）允许运行的总时长上限（从开始关闭起算，不含上面的等待时间），超时停机休眠 */
#define CFG_IGNOFF_CLOSE_MAX_MS     (20000U)
/** 电机停止后等待计数稳定（无 Hall 边沿）多久再保存 / 休眠（SR-LRN-302） */
#define CFG_POS_SETTLE_MS           (100U)

/* ========================================================================== */
/* 电机驱动（SR-MOT-0xx）                                                      */
/* ========================================================================== */
/** 方向极性：1 = 开启方向 A 相 PWM、B 相下管导通（SR-MOT-001）；0 = 反过来【待原理图】 */
#define CFG_MOTOR_OPEN_IS_A_PWM     (1)
#define CFG_DRV_WAKE_MS             (4U)        /**< SR-MOT-006 nSLEEP 拉高后 ≥3ms，取 4ms */
#define CFG_MOTOR_SOFTSTART_MS      (100U)      /**< SR-MOT-003 软起斜坡时间【待确认】 */
#define CFG_MOTOR_SOFTSTART_INIT_PM (300U)      /**< 软起初始占空比 30.0%（千分比） */
#define CFG_MOTOR_BRAKE_MS          (50U)       /**< 停止刹车保持时间（两下管导通），之后高阻 */
/** 停止刹车使能：1 = 停止时两下管导通 CFG_MOTOR_BRAKE_MS 后高阻；
 *  0 = 屏蔽刹车，停止时直接高阻滑行（状态机仍在 BRAKING 停留 CFG_MOTOR_BRAKE_MS 再回 IDLE）
 *  【临时置 0：排查发热，测试确认后恢复 1】 */
#define CFG_MOTOR_BRAKE_EN          (1U)
#define CFG_MOTOR_REV_WAIT_MS       (50U)       /**< SR-MOT-004 T_Rev 换向等待【待确认】 */
/** SR-MOT-005 电压补偿：1 = 按 Veff 目标调占空比，使 18~36V 下速度一致【待确认】 */
#define CFG_MOTOR_VCOMP_EN          (0U)
#define CFG_MOTOR_VEFF_TARGET_MV    (18000U)    /**< 电压补偿目标等效电压（取工作下限） */
#define CFG_MOTOR_DUTY_FIXED_PM     (700U)     /**< 不做电压补偿时的固定占空比    */
#define CFG_MOTOR_DUTY_MAX_PM       (1000U)     /**< 占空比上限                   */

/* ========================================================================== */
/* Hall 与堵转（SR-LRN-104 / SR-LRN-301 / SR-FLT-004）                         */
/* ========================================================================== */
/** 1 = 双 Hall 正交解码定方向；0 = 单 Hall（仅 HALL_01），方向取驱动方向 */
#define CFG_HALL_DUAL               (1)
/** 计数方向：0 = 正交解码"正向"即开启方向；1 = 取反（实测开启时计数减小则改 1）【待实测】 */
#define CFG_HALL_DIR_INVERT         (0)
#define CFG_STALL_TIMEOUT_MS        (150U)      /**< SR-LRN-104 T_Stall 100~200ms【待确认】 */
#define CFG_STALL_START_DELAY_MS    (200U)      /**< 起转后多久开始判堵转           */
/** 一路 Hall 有边沿、另一路连续无边沿达到此边沿数 → 判 Hall 故障 */
#define CFG_HALL_FAULT_EDGES        (12U)
/** 运行中非法跳变（两路同时变化）累计达到此值 → 判 Hall 故障 */
#define CFG_HALL_INVALID_MAX        (8U)
/** 边沿间隔超过此值视为极低速/停转，周期按饱和处理 */
#define CFG_HALL_EDGE_TIMEOUT_MS    (60U)

/* ========================================================================== */
/* 位置与学习（SR-LRN-xxx，单位：Hall 计数）                                    */
/* ========================================================================== */
#define CFG_POS_DELTA_CLOSE         (20+15)        /**< ΔClose 全关软挡点距机械挡点（原点）【待确认，参考值】 */
/**
 * 行程学习只撞全关机械挡点定原点（位置 = 0），以下位置均为距原点的 Hall 计数，实车标定：
 *   CFG_POS_N_TILT  起翘位置（SR-LRN-152）
 *   CFG_POS_N_OPEN  全开位置（全开软挡点）：一键全开 / 点动开启在此停止，须小于全开机械挡点并留余量
 */
#define CFG_POS_N_TILT              (476)       /**< 起翘位置 N_Tilt【待实车标定】 */
#define CFG_POS_N_OPEN              (3262)      /**< 全开位置 N_Open【待实车标定】 */
/** 全关 → 全开用时（ms），用于已学习时单次运行超时上限（SR-FLT-005）【待实车标定】 */
#define CFG_POS_T_FULL_MS           (8000U)
#define CFG_POS_TOL                 (8)         /**< 到位判定容差（判断"处于某位置"）   */
/** 到位提前量初值（停机指令后电机惯性 + 检测延迟走过的计数，之后按到位偏差闭环自学习，SR-LRN-153） */
#define CFG_POS_OVERRUN_INIT        (10)
#define CFG_POS_OVERRUN_MAX         (60)        /**< 提前量上限（防异常值）           */
/**
 * SR-LRN-303 运动中异常复位/掉电导致位置不可信时的策略【待确认】：
 *   0 = 置未学习（需完整重新学习）
 *   1 = 保留行程参数，进入"位置不可信"：仅点动，关闭方向点动到机械挡点堵转后自动校正原点并恢复已学习
 */
#define CFG_POS_LOST_STRATEGY       (1)
/** 已学习状态下关闭方向在该区域内堵转视为到达机械挡点，校正原点（SR-LRN-304） */
#define CFG_POS_ORIGIN_ZONE         (CFG_POS_DELTA_CLOSE + 30)

/* ========================================================================== */
/* 运行超时与热保护（SR-FLT-005 / SR-FLT-006）                                  */
/* ========================================================================== */
#define CFG_RUN_MAX_UNLEARNED_MS    (20000U)    /**< 未学习时单次运行上限           */
#define CFG_RUN_MAX_FACTOR_PCT      (150U)      /**< 已学习：全行程时间 × 1.5      */
#define CFG_RUN_MAX_MIN_MS          (3000U)     /**< 已学习时运行上限的下限         */
#define CFG_THERMAL_RUN_LIMIT_MS    (90000U)    /**< 累计运行时间超限 → 暂禁运动【待确认】 */
#define CFG_THERMAL_RECOVER_MS      (60000U)    /**< 热保护恢复时间【待确认】        */

/* ========================================================================== */
/* 驱动故障（SR-FLT-001 / SR-FLT-002）                                          */
/* ========================================================================== */
#define CFG_NFAULT_FILTER_MS        (3U)        /**< nFAULT 低电平确认时间（1ms 任务） */
#define CFG_FAULT_RETRY_MS          (1000U)     /**< 故障后重试间隔                 */
#define CFG_FAULT_RETRY_MAX         (3U)        /**< 重试次数上限，超过锁定到下次 IGN 循环【待确认】 */
#define CFG_FAULT_SLEEP_PULSE_MS    (2U)        /**< 复位时 nSLEEP 拉低保持时间       */

/* ========================================================================== */
/* 防夹（SR-AP-0xx）                                                            */
/*   比值类参数单位为千分比（‰），以电机 Hall 周期（经等效电压归一化）为负载指标 */
/* ========================================================================== */
#define CFG_AP_IN_JOG               (1)         /**< SR-AP-001 点动关闭时也做防夹 */
#define CFG_AP_BLANK_MS             (150U)      /**< SR-AP-005 启动屏蔽 100~200ms */
#define CFG_AP_MASK_CNT             (60)        /**< SR-AP-007 全关软挡点以上屏蔽区计数 */
#define CFG_AP_VREF_MV              (24000U)    /**< 归一化参考等效电压             */
#define CFG_AP_FAST_SHIFT           (1U)        /**< 快速滤波系数 1/2               */
#define CFG_AP_BASE_SHIFT           (5U)        /**< 基准自适应系数 1/32（跟随缓慢负载变化，SR-AP-003/004） */
#define CFG_AP_TRACK_BAND_PM        (100U)       /**< 偏差低于此值才更新基准（防止夹持时基准被拖高） */
#define CFG_AP_NOISE_PM             (100U)       /**< 噪声带：超出部分才积分           */
#define CFG_AP_ACC_LIMIT            (50000U)      /**< 积分阈值（‰·周期），对应约 100N【待标定】 */
#define CFG_AP_HARD_PM              (1000)      /**< 瞬时偏差阈值（硬夹）【待标定】    */
#define CFG_AP_ABS_RATIO_PM         (2000U)     /**< 相对学习基准的绝对上限（起步即夹）【待标定】 */
#define CFG_AP_VSTEP_MV             (1000U)     /**< SR-AP-006 50ms 内电压变化超此值视为电压阶跃 */
#define CFG_AP_VSTEP_HOLD_MS        (100U)      /**< 电压阶跃后冻结积分时间           */
#define CFG_AP_SEED_SHIFT           (3U)        /**< 每次完整关闭后学习基准更新系数 1/8 */

#endif /* CFG_SUNROOF_H */