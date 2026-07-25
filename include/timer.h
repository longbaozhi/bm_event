/**
 * @file    timer.h
 * @brief   软件定时器 — 倒计数 + HW/SW 双模式
 *
 * 到期流程：减 1 → remaining = reload（先重载）→ 回调 → remaining==0 则清理。
 *
 * 两种模式由 flags 字段控制：
 * - BM_TIMER_FLAG_HW：硬件定时器，ISR 原地回调 + 回调后立即从 active 链表清理
 * - 未设置        ：软件定时器，回调副本 post 到 work_queue，主循环回调后清理
 *
 * reload > 0 为周期定时器（到期后 remaining 自动赋为 reload 值），
 * reload == 0 为单次定时器（到期回调后 remaining==0 触发清理）。
 *
 * BM_TIMER_HW_ENABLE / BM_TIMER_SW_ENABLE 控制对应模块的编译裁剪。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 * 2026-07-25     longbaozhi   add new interface 'void bm_timer_change_period(bm_timer_t *tmr, uint32_t new_period)'
 */

#ifndef BM_TIMER_H__
#define BM_TIMER_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "bm_cfg.h"
#include "list.h"

/* ---- 标志 ---- */

#define BM_TIMER_FLAG_SW        0x00  /**< 软件定时器（主循环延迟回调） */
#define BM_TIMER_FLAG_HW        0x01  /**< 硬件定时器（ISR 原地回调） */

/* ---- 工作队列项（SW 定时器用）---- */

typedef struct bm_timer_work {
    bm_list_node_t  node;       /**< FIFO 链表节点 */
    struct bm_timer *timer;     /**< 到期定时器指针 */
    void           (*callback)(struct bm_timer *timer);  /**< 回调函数副本 */
} bm_timer_work_t;

/* ---- 定时器结构 ---- */

typedef struct bm_timer {
    bm_list_node_t  node;       /**< active 链表节点 */
    uint32_t        remaining;  /**< 剩余 tick，减到 0 时到期 */
    uint32_t        reload;     /**< 重装载值（0=单次，>0=周期 tick 数） */
    uint32_t        init_ticks; /**< 初始 tick 值，start/restart 时恢复 */
    uint8_t         flags;      /**< BM_TIMER_FLAG_HW */
    void          (*callback)(struct bm_timer *timer);  /**< 到期回调，用户设置 */
} bm_timer_t;

/* ---- API ---- */

/**
 * @brief 初始化定时器模块
 */
void bm_timer_init(void);

/**
 * @brief 创建定时器
 * @param flags    标志位（BM_TIMER_FLAG_HW 或 0）
 * @param ticks    初始 tick 数
 * @param reload   重装载值（0=单次，>0=周期）
 * @param callback 到期回调
 * @return 定时器指针，失败返回 NULL
 */
bm_timer_t *bm_timer_create(uint8_t flags, uint32_t ticks, uint32_t reload,
                             void (*callback)(bm_timer_t *timer));

/**
 * @brief 销毁定时器
 * @param tmr 定时器指针
 */
void bm_timer_delete(bm_timer_t *tmr);

/**
 * @brief 启动定时器（使用 create 时设置的 ticks 和 reload）
 * @param tmr 定时器指针
 */
void bm_timer_start(bm_timer_t *tmr);

/**
 * @brief 停止定时器
 * @param tmr 定时器指针
 */
void bm_timer_stop(bm_timer_t *tmr);

/**
 * @brief 重启定时器（等价于 stop + start）
 * @param tmr 定时器指针
 */
void bm_timer_restart(bm_timer_t *tmr);

/**
 * @brief 查询定时器是否在运行
 * @param tmr 定时器指针
 * @return 1=运行中，0=已停止
 */
int bm_timer_is_active(const bm_timer_t *tmr);

/**
 * @brief 查询剩余 tick 数
 * @param tmr 定时器指针
 * @return 剩余 tick 数
 */
uint32_t bm_timer_remaining(const bm_timer_t *tmr);

/**
 * @brief 获取系统 tick 计数值
 * @return 累计 tick 数
 */
uint32_t bm_tick_get(void);

/**
 * @brief 改变定时器运行周期
 * @param tmr        定时器指针
 * @param new_period 新tick值
 */
void bm_timer_change_period(bm_timer_t* tmr, uint32_t new_period);

/**
 * @brief SysTick ISR 入口（逐 tick 递减、到期处理）
 * @param inc tick 增量（通常为 1）
 */
void bm_timer_tick(uint32_t inc);

/**
 * @brief 主循环调用：消费 work_queue 中的 SW 定时器回调
 */
void bm_timer_process(void);

/**
 * @brief 诊断信息打印
 */
void bm_timer_diagnose(void);

#ifdef __cplusplus
}
#endif

#endif /* BM_TIMER_H__ */
