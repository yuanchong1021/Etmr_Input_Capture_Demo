/**
 * @file    nvm_mgr.h
 * @brief   服务层：学习数据 / 位置的非易失存储（D-Flash 记录轮转，SR-LRN-001/002/302）
 *
 * @details D-Flash 前两个扇区（各 512B）做乒乓区，每条记录 32B（16 条/扇区），追加写，
 *          当前扇区写满后擦除另一扇区继续写；上电扫描两扇区，取 CRC 正确且序号最大的记录。
 *          每条记录写入后回读校验。只应在电机停止时调用写接口（擦除阻塞数 ms）。
 */
#ifndef NVM_MGR_H
#define NVM_MGR_H

#include "types.h"

/* 记录标志位 */
#define NVM_FLAG_LEARNED    (0x01U)     /**< 学习完成 */
#define NVM_FLAG_POS_VALID  (0x02U)     /**< 位置可信（停止且已稳定时写入） */

/** 业务数据（不含存储头尾） */
typedef struct {
    u8   flags;          /**< NVM_FLAG_* */
    s32  pos;            /**< 当前 Hall 计数 */
    u16  n_full;         /**< 全行程 */
    u16  t_full_ms;      /**< 学习时全行程用时 */
    u16  ap_seed_us;     /**< 防夹学习基准 */
    u16  ovr_open;       /**< 开启方向惯性超程 */
    u16  ovr_close;      /**< 关闭方向惯性超程 */
} nvm_data_t;

/**
 * @brief      扫描 D-Flash。返回 RET_OK 表示找到有效记录并填入 *out；否则 *out 清零。
 * @param[out] out  读出的业务数据
 * @retval     RET_OK   找到有效记录
 * @retval     RET_ERR  无有效记录（首次上电或数据全部损坏）
 * @note       同时初始化 Flash 驱动，并确定下一次写入的扇区与槽位。
 */
ret_t NVM_MGR_Init(nvm_data_t *out);

/**
 * @brief      保存（与上次内容相同则跳过）。同步执行，含回读校验。
 * @param[in]  data  待保存的业务数据
 * @retval     RET_OK   保存成功（或内容未变化）
 * @retval     RET_ERR  两次尝试均失败
 * @note       阻塞，可能包含一次扇区擦除；只在电机停止时调用。
 */
ret_t NVM_MGR_Save(const nvm_data_t *data);

/**
 * @brief   最近一次成功写入（或读取）的数据。
 * @return  指向模块内部缓存的只读指针
 */
const nvm_data_t *NVM_MGR_Last(void);

/**
 * @brief      CRC16-CCITT（供测试）。
 * @details    多项式 0x1021，初值 0xFFFF，不反射，无结果异或。
 * @param[in]  p    数据指针
 * @param[in]  len  数据长度（字节）
 * @return     CRC 值
 */
u16   NVM_MGR_Crc16(const u8 *p, u32 len);

#endif /* NVM_MGR_H */
