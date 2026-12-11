/**
 * @file    nvm_mgr.c
 * @brief   服务层：D-Flash 记录轮转实现
 *
 * @details 记录格式（32B，8B 对齐）：
 *            off  0  u32 magic      'SRF1'
 *            off  4  u32 seq        递增序号（0xFFFFFFFF 视为空）
 *            off  8  u8  version / u8 flags / u16 n_full
 *            off 12  s32 pos
 *            off 16  u16 t_full_ms / u16 ap_seed_us
 *            off 20  u16 ovr_open  / u16 ovr_close
 *            off 24  u32 reserved
 *            off 28  u16 reserved2
 *            off 30  u16 crc16（覆盖 off 0..29，即 crc 字段之前的 30 字节）
 *
 *          寿命估算：每次运动最多写 2 条（起动标记 + 停止位置），16 条/扇区，
 *          两扇区轮转 → 每次擦除对应 16 次写；D-Flash 擦写寿命按 10 万次计，可支持约 160 万次运动。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "nvm_mgr.h"
#include "hal_flash.h"
#include <string.h>

/* ========================================================================== */
/* 宏定义                                                                      */
/* ========================================================================== */
#define NVM_BASE_ADDR       (0x10000000UL)          /* D-Flash 起始 */
#define NVM_SECTOR_NUM      (2U)                    /* 轮转使用的扇区数 */
#define NVM_REC_SIZE        (32U)                   /* 单条记录大小（字节） */
#define NVM_REC_PER_SEC     (HAL_FLASH_SECTOR_SIZE / NVM_REC_SIZE)  /* 每扇区记录数 */
#define NVM_MAGIC           (0x31465253UL)          /* 'S''R''F''1' 小端 */
#define NVM_VERSION         (1U)                    /* 记录格式版本，格式变更时递增 */
#define NVM_SEQ_EMPTY       (0xFFFFFFFFUL)          /* 擦除后的序号值，视为空 */

/* ========================================================================== */
/* 类型定义                                                                    */
/* ========================================================================== */
/* Flash 中的记录结构（布局见文件头，必须正好 32 字节） */
typedef struct {
    u32 magic;          /* 魔数 NVM_MAGIC */
    u32 seq;            /* 递增序号 */
    u8  version;        /* 格式版本 */
    u8  flags;          /* NVM_FLAG_* */
    u16 n_full;         /* 全行程 */
    s32 pos;            /* 当前位置 */
    u16 t_full_ms;      /* 全行程用时 */
    u16 ap_seed_us;     /* 防夹学习基准 */
    u16 ovr_open;       /* 开启方向超程 */
    u16 ovr_close;      /* 关闭方向超程 */
    u32 reserved;       /* 保留（写 0xFF） */
    u16 reserved2;      /* 保留（写 0xFF） */
    u16 crc;            /* CRC16，覆盖前 30 字节 */
} nvm_rec_t;

/* 编译期检查：记录结构大小必须等于 NVM_REC_SIZE，否则数组长度为 -1 编译报错 */
typedef char nvm_rec_size_check[(sizeof(nvm_rec_t) == NVM_REC_SIZE) ? 1 : -1];

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static nvm_data_t s_last;           /* 最近一次有效数据（读出或写入） */
static u32        s_seq;            /* 最近一条有效记录的序号 */
static u8         s_sec;            /* 当前写入扇区 */
static u8         s_slot;           /* 下一个空槽 */
static bool       s_have;           /* 已有有效记录 */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      计算记录地址。
 * @param[in]  sec   扇区号（0 ~ NVM_SECTOR_NUM-1）
 * @param[in]  slot  扇区内槽号（0 ~ NVM_REC_PER_SEC-1）
 * @return     记录的 Flash 地址
 */
static u32 rec_addr(u8 sec, u8 slot)
{
    return NVM_BASE_ADDR + ((u32)sec * HAL_FLASH_SECTOR_SIZE) + ((u32)slot * NVM_REC_SIZE);
}

/* ========================================================================== */
/* 对外接口（CRC）                                                             */
/* ========================================================================== */

/**
 * @brief      计算 CRC16-CCITT（0x1021，初值 0xFFFF）。
 * @param[in]  p    数据指针
 * @param[in]  len  长度（字节）
 * @return     CRC 值
 */
u16 NVM_MGR_Crc16(const u8 *p, u32 len)
{
    u16 crc = 0xFFFFU;  /* 初值 */
    u32 i;
    u8  b;

    for (i = 0U; i < len; i++)
    {
        /* 当前字节移入高 8 位 */
        crc ^= (u16)((u16)p[i] << 8);
        /* 逐位移位，最高位为 1 时异或多项式 */
        for (b = 0U; b < 8U; b++)
        {
            crc = ((crc & 0x8000U) != 0U) ? (u16)((crc << 1) ^ 0x1021U) : (u16)(crc << 1);
        }
    }
    return crc;
}

/**
 * @brief      判断记录是否有效。
 * @details    魔数、版本正确，序号非空，且 CRC 校验通过。
 * @param[in]  r  记录指针
 * @return     true = 有效
 */
static bool rec_valid(const nvm_rec_t *r)
{
    return (r->magic == NVM_MAGIC) && (r->version == NVM_VERSION) && (r->seq != NVM_SEQ_EMPTY) &&
           (r->crc == NVM_MGR_Crc16((const u8 *)r, NVM_REC_SIZE - 2U));
}

/**
 * @brief      判断记录区是否为擦除态（全 0xFF）。
 * @param[in]  r  记录指针
 * @return     true = 空白，可直接编程
 */
static bool rec_blank(const nvm_rec_t *r)
{
    const u32 *w = (const u32 *)r;  /* 按字检查 */
    u8 i;
    for (i = 0U; i < (NVM_REC_SIZE / 4U); i++)
    {
        if (w[i] != 0xFFFFFFFFUL) { return false; }
    }
    return true;
}

/**
 * @brief      记录结构 → 业务数据。
 * @param[in]  r  记录
 * @param[out] d  业务数据
 */
static void to_data(const nvm_rec_t *r, nvm_data_t *d)
{
    d->flags      = r->flags;
    d->pos        = r->pos;
    d->n_full     = r->n_full;
    d->t_full_ms  = r->t_full_ms;
    d->ap_seed_us = r->ap_seed_us;
    d->ovr_open   = r->ovr_open;
    d->ovr_close  = r->ovr_close;
}

/**
 * @brief      比较两份业务数据是否完全相同（逐字段比较，避免结构体填充字节影响）。
 * @param[in]  a  数据 A
 * @param[in]  b  数据 B
 * @return     true = 相同
 */
static bool data_equal(const nvm_data_t *a, const nvm_data_t *b)
{
    return (a->flags == b->flags) && (a->pos == b->pos) && (a->n_full == b->n_full) &&
           (a->t_full_ms == b->t_full_ms) && (a->ap_seed_us == b->ap_seed_us) &&
           (a->ovr_open == b->ovr_open) && (a->ovr_close == b->ovr_close);
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief      初始化：扫描两扇区，找出序号最大的有效记录。
 * @param[out] out  读出的业务数据（无有效记录时为全 0）
 * @retval     RET_OK   找到有效记录
 * @retval     RET_ERR  无有效记录
 */
ret_t NVM_MGR_Init(nvm_data_t *out)
{
    nvm_rec_t r;                        /* 读缓冲 */
    u8  sec, slot;
    u32 best_seq = 0U;                  /* 目前找到的最大序号 */
    u8  best_sec = 0U, best_slot = 0U;  /* 最大序号记录所在位置 */

    HAL_FLASH_Init();
    s_have = false;
    (void)memset(&s_last, 0, sizeof(s_last));

    /* 遍历所有扇区的所有槽位 */
    for (sec = 0U; sec < NVM_SECTOR_NUM; sec++)
    {
        for (slot = 0U; slot < NVM_REC_PER_SEC; slot++)
        {
            HAL_FLASH_Read(rec_addr(sec, slot), &r, NVM_REC_SIZE);
            if (rec_valid(&r) && (!s_have || (r.seq > best_seq)))
            {
                s_have    = true;
                best_seq  = r.seq;
                best_sec  = sec;
                best_slot = slot;
                to_data(&r, &s_last);
            }
        }
    }

    if (s_have)
    {
        /* 下次从最新记录的下一个槽位继续写 */
        s_seq  = best_seq;
        s_sec  = best_sec;
        s_slot = (u8)(best_slot + 1U);
    }
    else
    {
        s_seq  = 0U;
        s_sec  = NVM_SECTOR_NUM - 1U;   /* 首次写入时会切到扇区 0 并擦除 */
        s_slot = NVM_REC_PER_SEC;
    }

    *out = s_last;
    return s_have ? RET_OK : RET_ERR;
}

/**
 * @brief      保存一条新记录（追加写 + 回读校验，最多尝试 2 次）。
 * @details    1. 内容与上次相同直接返回；
 *             2. 当前扇区已满或下一槽非空白时，切换到另一扇区并擦除；
 *             3. 组装记录（保留字段为 0xFF）、计算 CRC；
 *             4. 编程并回读比较；失败则换下一槽重试。
 * @param[in]  data  业务数据
 * @retval     RET_OK   成功
 * @retval     RET_ERR  失败
 */
ret_t NVM_MGR_Save(const nvm_data_t *data)
{
    nvm_rec_t r;        /* 待写记录 */
    nvm_rec_t chk;      /* 空白检查 / 回读缓冲 */
    u32 addr;           /* 本次写入地址 */
    u8  tries;          /* 尝试次数 */

    /* 内容未变化：跳过，减少擦写次数 */
    if (s_have && data_equal(data, &s_last))
    {
        return RET_OK;
    }

    for (tries = 0U; tries < 2U; tries++)
    {
        /* 当前扇区满（或下一槽非空）→ 擦另一扇区 */
        if (s_slot < NVM_REC_PER_SEC)
        {
            HAL_FLASH_Read(rec_addr(s_sec, s_slot), &chk, NVM_REC_SIZE);
        }
        if ((s_slot >= NVM_REC_PER_SEC) || !rec_blank(&chk))
        {
            s_sec  = (u8)((s_sec + 1U) % NVM_SECTOR_NUM);
            s_slot = 0U;
            if (HAL_FLASH_EraseSector(rec_addr(s_sec, 0U)) != RET_OK)
            {
                continue;
            }
        }

        /* 组装记录：先全部填 0xFF（保留字段保持擦除态），再写各字段 */
        (void)memset(&r, 0xFF, sizeof(r));
        r.magic      = NVM_MAGIC;
        r.seq        = s_seq + 1U;
        r.version    = NVM_VERSION;
        r.flags      = data->flags;
        r.n_full     = data->n_full;
        r.pos        = data->pos;
        r.t_full_ms  = data->t_full_ms;
        r.ap_seed_us = data->ap_seed_us;
        r.ovr_open   = data->ovr_open;
        r.ovr_close  = data->ovr_close;
        r.crc        = NVM_MGR_Crc16((const u8 *)&r, NVM_REC_SIZE - 2U);

        addr = rec_addr(s_sec, s_slot);
        s_slot++;                               /* 无论成败该槽都已占用 */
        if (HAL_FLASH_Program(addr, &r, NVM_REC_SIZE) != RET_OK)
        {
            continue;
        }
        /* 回读校验 */
        HAL_FLASH_Read(addr, &chk, NVM_REC_SIZE);
        if (memcmp(&chk, &r, NVM_REC_SIZE) != 0)
        {
            continue;
        }

        /* 写入成功：更新缓存 */
        s_seq  = r.seq;
        s_last = *data;
        s_have = true;
        return RET_OK;
    }
    return RET_ERR;
}

/**
 * @brief   获取最近一次有效数据。
 * @return  内部缓存只读指针
 */
const nvm_data_t *NVM_MGR_Last(void)
{
    return &s_last;
}
