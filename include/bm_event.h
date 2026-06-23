/**
 * @file    bm_event.h
 * @brief   框架顶层入口 — 初始化、调度、全局状态
 *
 * 用户只需包含此头文件即可使用全框架。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 */

#ifndef BM_EVENT_H__
#define BM_EVENT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "bm_cfg.h"
#include "bm_port.h"
#include "actor.h"
#include "timer.h"

/* ---- 调度器 ---- */

typedef struct {
    bm_list_t    actor_list;                        /**< 所有 actor 的调度链表 */
    bm_actor_t  *actor_table[BM_ACTOR_POOL_SIZE];  /**< ID -> actor 查找表 */
    uint16_t     pending_msgs;                     /**< 全局待分发消息数，bm_event_has_work() 据此 O(1) 判断 */
} bm_event_sched_t;

extern bm_event_sched_t g_actor_sched;

/* ---- API ---- */

/**
 * @brief 初始化框架（调度器 + slab + timer）
 */
void bm_event_init(void);

/**
 * @brief 遍历所有 actor，dispatch 全部待处理消息
 * @return 已处理消息数（0=无消息）
 */
int bm_event_dispatch(void);

/**
 * @brief 调度主循环（timer_process + dispatch + idle）
 */
void bm_event_run(void);

/**
 * @brief 检查是否有待分发的消息
 * @return 1=有，0=无
 */
static inline int bm_event_has_work(void)
{
    return g_actor_sched.pending_msgs > 0;
}

/**
 * @brief 获取系统累计 tick 数
 * @return 自 bm_event_init 以来的 tick 总数
 */
static inline uint32_t bm_event_tick_get(void)
{
    return bm_tick_get();
}

/**
 * @brief SysTick ISR 处理函数，应在 SysTick_Handler 中调用
 * @param inc 本次中断产生的 tick 数（通常为 1）
 */
static inline void bm_event_systick_handler(uint32_t inc)
{
    bm_timer_tick(inc);
}

/**
 * @brief 打印框架诊断信息（slab/actor/timer 使用率 + 待分发消息数）
 */
void bm_event_diagnose(void);

#ifdef __cplusplus
}
#endif

#endif /* BM_EVENT_H__ */
