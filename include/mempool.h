/**
 * @file    mempool.h
 * @brief   固定大小对象池，O(1) 分配/释放
 *
 * 空闲对象自身首字串联为 free list，零额外内存开销。
 * 最小对象 4 字节（sizeof(void*)）。所有内存编译期静态分配。
 *
 * 适用场景：actor / timer 等固定大小结构体的分配。
 * 变长小对象（msg、msg data）请使用 slab.h。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version (原名 slab)
 * 2026-06-10     longboazhi   从 slab 重命名为 mempool，专注固定大小对象池
 */

#ifndef BM_MEMPOOL_H__
#define BM_MEMPOOL_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

/* ---- 类型定义 ---- */

typedef struct {
    void        *free_list;   /**< 空闲对象链表头 */
    char        *pool_start;  /**< 静态内存池起始地址（断言调试用，检查指针归属） */
    unsigned int obj_size;    /**< 单个对象大小（内部对齐到 4 字节边界） */
    unsigned int obj_count;   /**< 对象池总容量 */
    unsigned int free_count;  /**< 当前空闲对象数量 */
} bm_mempool_t;

/* ---- API ---- */

/**
 * @brief 初始化 mempool
 * @param pool      mempool 控制块
 * @param obj_size  单个对象大小（内部对齐到 4 字节）
 * @param obj_count 对象池容量
 * @param buf       用户提供的静态内存数组
 */
void bm_mempool_init(bm_mempool_t *pool, unsigned int obj_size,
                     unsigned int obj_count, void *buf);

/**
 * @brief 分配一个对象
 * @param pool mempool 控制块
 * @return 对象指针，耗尽返回 NULL
 */
void *bm_mempool_alloc(bm_mempool_t *pool);

/**
 * @brief 释放对象，归还空闲链表
 * @param pool mempool 控制块
 * @param ptr  由 bm_mempool_alloc() 返回的有效指针
 */
void bm_mempool_free(bm_mempool_t *pool, void *ptr);

/**
 * @brief 查询当前空闲对象数量
 * @param pool mempool 控制块
 * @return 空闲数量
 */
static inline unsigned int bm_mempool_free_count(const bm_mempool_t *pool)
{
    return pool->free_count;
}

#ifdef __cplusplus
}
#endif

#endif /* BM_MEMPOOL_H__ */
