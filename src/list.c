/**
 * @file    list.c
 * @brief   侵入式单向链表实现
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 */

#include "list.h"
#include "bm_port.h"

/* ---- push_back（O(1)）---- */

void bm_list_push_back(bm_list_t *list, bm_list_node_t *node)
{
    node->next = NULL;
    list->tail->next = node;
    list->tail = node;
    list->count++;
}

/* ---- push_front（O(1)）---- */

void bm_list_push_front(bm_list_t *list, bm_list_node_t *node)
{
    node->next = list->head.next;
    list->head.next = node;

    if (list->tail == &list->head) {
        list->tail = node;
    }
    list->count++;
}

/* ---- pop_front（O(1)）---- */

bm_list_node_t *bm_list_pop_front(bm_list_t *list)
{
    bm_list_node_t *node = list->head.next;

    if (node == NULL) {
        return NULL;
    }

    list->head.next = node->next;

    if (list->tail == node) {
        list->tail = &list->head;
    }
    list->count--;

    node->next = NULL;
    return node;
}

/* ---- insert_after（O(1)）---- */

void bm_list_insert_after(bm_list_t *list, bm_list_node_t *prev,
                           bm_list_node_t *node)
{
    node->next = prev->next;
    prev->next = node;

    if (list->tail == prev) {
        list->tail = node;
    }
    list->count++;
}

/* ---- remove（O(n)）---- */

void bm_list_remove(bm_list_t *list, bm_list_node_t *node)
{
    bm_list_node_t *prev = &list->head;

    while (prev->next != NULL && prev->next != node) {
        prev = prev->next;
    }

    BM_ASSERT(prev->next == node);  /* 节点在链表中 */

    if (prev->next != node) {
        return;
    }

    prev->next = node->next;

    if (list->tail == node) {
        list->tail = prev;
    }
    list->count--;

    node->next = NULL;
}

/* ---- insert_sorted（升序，O(n)）---- */

void bm_list_insert_sorted(bm_list_t *list, bm_list_node_t *node,
                            bm_list_cmp_fn_t cmp)
{
    bm_list_node_t *prev = &list->head;

    while (prev->next != NULL) {
        if (cmp(node, prev->next) < 0) {
            break;
        }
        prev = prev->next;
    }

    node->next = prev->next;
    prev->next = node;

    if (node->next == NULL) {
        list->tail = node;
    }
    list->count++;
}
