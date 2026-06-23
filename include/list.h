/**
 * @file    list.h
 * @brief   侵入式单向链表（头哨兵 + 尾指针）
 *
 * 单向链表，节点嵌入宿主结构体。head 为哨兵（不存数据），tail 指向末节点。
 * push_back / pop_front 均为 O(1)，remove 需遍历前驱 O(n)。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 */

#ifndef BM_LIST_H__
#define BM_LIST_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

/* ---- 类型定义 ---- */

/** @brief 链表节点（嵌入宿主结构体） */
typedef struct bm_list_node {
    struct bm_list_node *next;
} bm_list_node_t;

/** @brief 链表控制块 */
typedef struct {
    bm_list_node_t  head;   /**< 头哨兵，head.next 为首节点 */
    bm_list_node_t *tail;   /**< 尾节点，空链表时指向 &head */
    unsigned int    count;  /**< 节点计数 */
} bm_list_t;

/** @brief 节点比较函数（有序插入用） */
typedef int (*bm_list_cmp_fn_t)(bm_list_node_t *a, bm_list_node_t *b);

/* ---- 容器宏 ---- */

/**
 * @brief 从节点指针反推宿主结构体指针
 */
#define BM_LIST_ENTRY(node, type, member) \
    ((type *)((char *)(node) - (char *)(&((type *)0)->member)))

/**
 * @brief 遍历链表
 * @param pos  循环变量（bm_list_node_t *）
 * @param list 链表指针
 */
#define bm_list_for_each(pos, list) \
    for ((pos) = (list)->head.next; (pos) != NULL; (pos) = (pos)->next)

/**
 * @brief 安全遍历（允许循环体内删除当前节点）
 * @param pos  当前节点
 * @param tmp  临时保存的下一个节点
 * @param list 链表指针
 */
#define bm_list_for_each_safe(pos, tmp, list) \
    for ((pos) = (list)->head.next, \
         (tmp) = (pos) ? (pos)->next : NULL; \
         (pos) != NULL; \
         (pos) = (tmp), (tmp) = (pos) ? (pos)->next : NULL)

/* ---- API ---- */

/**
 * @brief 初始化链表
 * @param list 链表指针
 */
static inline void bm_list_init(bm_list_t *list)
{
    list->head.next = NULL;
    list->tail = &list->head;
    list->count = 0;
}

/**
 * @brief 链表是否为空
 * @param list 链表指针
 * @return 1=空，0=非空
 */
static inline int bm_list_is_empty(const bm_list_t *list)
{
    return list->head.next == NULL;
}

/**
 * @brief 返回节点数量
 * @param list 链表指针
 * @return 节点数
 */
static inline unsigned int bm_list_count(const bm_list_t *list)
{
    return list->count;
}

/**
 * @brief 取首节点
 * @param list 链表指针
 * @return 首节点，空链表返回 NULL
 */
static inline bm_list_node_t *bm_list_first(const bm_list_t *list)
{
    return list->head.next;
}

/**
 * @brief 取尾节点
 * @param list 链表指针
 * @return 尾节点，空链表返回 NULL
 */
static inline bm_list_node_t *bm_list_last(const bm_list_t *list)
{
    if (bm_list_is_empty(list)) {
        return NULL;
    }
    return list->tail;
}

/* ---- 非内联操作（list.c 中实现）---- */

/**
 * @brief 尾部追加节点（FIFO 入队，O(1)）
 * @param list 链表指针
 * @param node 待追加节点
 */
void bm_list_push_back(bm_list_t *list, bm_list_node_t *node);

/**
 * @brief 头部插入节点（LIFO 入栈，O(1)）
 * @param list 链表指针
 * @param node 待插入节点
 */
void bm_list_push_front(bm_list_t *list, bm_list_node_t *node);

/**
 * @brief 头部弹出节点（FIFO 出队 / LIFO 出栈，O(1)）
 * @param list 链表指针
 * @return 弹出节点，空链表返回 NULL
 */
bm_list_node_t *bm_list_pop_front(bm_list_t *list);

/**
 * @brief 在指定节点之后插入（O(1)）
 * @param list 链表指针
 * @param prev 前驱节点
 * @param node 待插入节点
 */
void bm_list_insert_after(bm_list_t *list, bm_list_node_t *prev,
                           bm_list_node_t *node);

/**
 * @brief 从链表中移除指定节点（O(n)）
 * @param list 链表指针
 * @param node 待移除节点
 */
void bm_list_remove(bm_list_t *list, bm_list_node_t *node);

/**
 * @brief 有序插入（升序，O(n)）
 * @param list 链表指针
 * @param node 待插入节点
 * @param cmp  比较函数
 */
void bm_list_insert_sorted(bm_list_t *list, bm_list_node_t *node,
                           bm_list_cmp_fn_t cmp);

#ifdef __cplusplus
}
#endif

#endif /* BM_LIST_H__ */
