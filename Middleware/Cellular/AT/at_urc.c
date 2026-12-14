/**
 * @file at_urc.c
 * @brief Immutable longest-prefix-first routing.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "at_engine.h"
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Register component-owned node in at. @return True only on successful insertion. */
bool at_register(AtEngine_t *at, AtUrcNode_t *node)
{
    if (!at || at->frozen || !node || !node->prefix || !*node->prefix || !node->handler)
    {
        return false;
    }
    AtUrcNode_t **place = &at->nodes;
    size_t n = strlen(node->prefix);
    for (AtUrcNode_t *it = at->nodes; it; it = it->next)
    {
        if (node == it || !strcmp(it->prefix, node->prefix))
        {
            return false;
        }
        if (strlen(it->prefix) >= n)
        {
            place = &it->next;
        }
    }
    node->next = *place;
    *place = node;
    return true;
}

/** Freeze at before processing input. */
void at_freeze(AtEngine_t *at)
{
    at->frozen = true;
}
