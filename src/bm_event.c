/**
 * @file    bm_event.c
 * @brief   框架顶层实现 — 初始化、调度循环
 *
 * 调度策略：遍历 actor_list，每个 actor 一次性 dispatch 完所有消息。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 */

#include "bm_event.h"
#include "bm_port.h"
#include "slab.h"
#include <stddef.h>

/* ---- 全局调度器单例 ---- */

bm_event_sched_t g_actor_sched;

/* ---- 弱函数默认实现（用户可覆盖）---- */

__attribute__((weak)) void bm_log_printf(const char *fmt, ...)
{
    (void)fmt;
}

__attribute__((weak)) void bm_assert_handler(const char *file, int line)
{
    (void)file;
    (void)line;
    for (;;) {}
}

/* ---- 初始化 ---- */

void bm_event_init(void)
{
    unsigned int i;

    BM_LOG("init");

    bm_list_init(&g_actor_sched.actor_list);
    g_actor_sched.pending_msgs = 0;
    for (i = 0; i < BM_ACTOR_POOL_SIZE; i++) {
        g_actor_sched.actor_table[i] = NULL;
    }

    bm_actor_init();
    bm_timer_init();
}

/* ---- dispatch：遍历 actor_list，每个 actor 一次性处理完所有消息 ---- */

int bm_event_dispatch(void)
{
    bm_list_node_t *actor_node;
    bm_list_node_t *safe_next;
    bm_list_node_t *msg_node;
    bm_msg_t       *msg;
    int             processed = 0;
    uint32_t        primask;

    bm_list_for_each_safe(actor_node, safe_next, &g_actor_sched.actor_list) {
        bm_actor_t *actor = BM_LIST_ENTRY(actor_node, bm_actor_t, sched_node);

        for (;;) {
            primask = bm_enter_critical();
            msg_node = bm_queue_get(&actor->queue);
            if (msg_node != NULL) {
                g_actor_sched.pending_msgs--;
            }
            bm_exit_critical(primask);

            if (msg_node == NULL) break;

            msg = BM_LIST_ENTRY(msg_node, bm_msg_t, node);

            BM_ASSERT(actor->handler != NULL);
            actor->handler(actor->user_data, msg);
            bm_msg_free(msg);
            processed++;

            /* handler 中可能调用了 bm_actor_delete(self) */
            if (actor->handler == NULL) {
                break;
            }
        }
    }

    return processed;
}

/* ---- 主循环 ---- */

/**
 * @brief 空闲回调（弱函数，用户需覆盖以降低功耗）
 *
 * 无消息待分发且无 SW 定时器回调时调用。用户应在此实现 CPU 休眠，
 * 如 __WFI() 或进入低功耗模式，由 SysTick 中断唤醒后继续调度。
 */
__attribute__((weak)) void bm_event_on_idle(void)
{
}

void bm_event_run(void)
{
    for (;;) {
        bm_timer_process();

        if (bm_event_dispatch() == 0) {
            bm_event_on_idle();
        }
    }
}

/* ---- 诊断 ---- */

void bm_event_diagnose(void)
{
    BM_LOG("--- diagnose ---");
    BM_LOG("slab free_pages=%u total_pages=%u",
           bm_slab_free_pages(), (unsigned)BM_SLAB_PAGE_COUNT);
    bm_actor_diagnose();
    bm_timer_diagnose();
    BM_LOG("msgs pending=%u", (unsigned)g_actor_sched.pending_msgs);
}
