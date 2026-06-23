/**
 * @file    queue.h
 * @brief   FIFO 消息队列（基于 bm_list_t 的语义化包装）
 *
 * 每个 actor 拥有独立 queue 接收事件消息。全部内联，零开销。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 */

#ifndef BM_QUEUE_H__
#define BM_QUEUE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "list.h"

/* ---- 类型定义 ---- */

/** @brief 队列控制块（即链表，FIFO 语义） */
typedef bm_list_t bm_queue_t;

/* ---- API ---- */

/**
 * @brief 初始化队列
 * @param q 队列指针
 */
static inline void bm_queue_init(bm_queue_t *q)
{
    bm_list_init(q);
}

/**
 * @brief 队列是否为空
 * @param q 队列指针
 * @return 1=空，0=非空
 */
static inline int bm_queue_is_empty(const bm_queue_t *q)
{
    return bm_list_is_empty(q);
}

/**
 * @brief 队列中消息数量
 * @param q 队列指针
 * @return 消息数
 */
static inline unsigned int bm_queue_count(const bm_queue_t *q)
{
    return bm_list_count(q);
}

/**
 * @brief 入队（FIFO 尾部追加）
 * @param q    队列指针
 * @param node 消息中嵌入的链表节点
 */
static inline void bm_queue_put(bm_queue_t *q, bm_list_node_t *node)
{
    bm_list_push_back(q, node);
}

/**
 * @brief 出队（FIFO 头部取出）
 * @param q 队列指针
 * @return 消息节点，空队列返回 NULL
 */
static inline bm_list_node_t *bm_queue_get(bm_queue_t *q)
{
    return bm_list_pop_front(q);
}

/**
 * @brief 查看队首（不出队）
 * @param q 队列指针
 * @return 队首节点，空队列返回 NULL
 */
static inline bm_list_node_t *bm_queue_peek(const bm_queue_t *q)
{
    return bm_list_first(q);
}

/**
 * @brief 消息出队后反推宿主结构体
 * @param node   出队得到的 bm_list_node_t *
 * @param type   宿主消息结构体类型
 * @param member 宿主结构体中 bm_list_node_t 的成员名
 */
#define BM_QUEUE_MSG(node, type, member)  BM_LIST_ENTRY(node, type, member)

#ifdef __cplusplus
}
#endif

#endif /* BM_QUEUE_H__ */
