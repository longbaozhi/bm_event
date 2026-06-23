/**
 * @file    bm_cfg.h
 * @brief   框架配置裁剪入口
 *
 * 所有宏可通过编译器 -D 覆盖。按模块分为 Actor 池、Slab 池、定时器池、调试。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 * 2026-06-10     longboazhi   移除 data_pool，新增 slab 池配置
 */

#ifndef BM_CFG_H__
#define BM_CFG_H__

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Actor 池 ---- */

#ifndef BM_ACTOR_POOL_SIZE
#define BM_ACTOR_POOL_SIZE      8       /**< actor 最大数量 */
#endif

/* ---- Slab 多级分配器 ----
 *
 * bm_msg_t 当前约 20 字节（含新增 flags 字段），走 32B size class。
 * 每条消息比旧专用 msg slab（精确 16B）多占 1 倍内存。
 * 如果消息量大，考虑调整 BM_SLAB_POOL_SIZE 或减少 BM_ACTOR_POOL_SIZE。
 */

#ifndef BM_SLAB_POOL_SIZE
#define BM_SLAB_POOL_SIZE       4096    /**< slab 内存池总大小（字节） */
#endif

#ifndef BM_SLAB_PAGE_SIZE
#define BM_SLAB_PAGE_SIZE       128     /**< slab 每页字节数 */
#endif

#define BM_SLAB_PAGE_COUNT      (BM_SLAB_POOL_SIZE / BM_SLAB_PAGE_SIZE)  /**< 总页数（自动计算） */

#if (BM_SLAB_POOL_SIZE % BM_SLAB_PAGE_SIZE) != 0
#error "BM_SLAB_POOL_SIZE must be a multiple of BM_SLAB_PAGE_SIZE"
#endif

#if BM_SLAB_PAGE_COUNT > 32
#error "BM_SLAB_PAGE_COUNT must be <= 32 (free_page_map/partial_map are uint32_t bitmaps)"
#endif

/* ---- 定时器池 ---- */

#ifndef BM_TIMER_POOL_SIZE
#define BM_TIMER_POOL_SIZE      8       /**< timer 最大数量 */
#endif

#ifndef BM_TIMER_HW_ENABLE
#define BM_TIMER_HW_ENABLE      1       /**< 启用硬件定时器（ISR 原地回调） */
#endif

#ifndef BM_TIMER_SW_ENABLE
#define BM_TIMER_SW_ENABLE      1       /**< 启用软件定时器（主循环延迟回调） */
#endif

/* ---- 调试 ---- */

#ifndef BM_LOG_ENABLE
#define BM_LOG_ENABLE           1       /**< 启用运行时日志 */
#endif

#ifndef BM_ASSERT_ENABLE
#define BM_ASSERT_ENABLE        1       /**< 启用断言 */
#endif

#ifdef __cplusplus
}
#endif

#endif /* BM_CFG_H__ */
