#ifndef BTREE_RAM_H
#define BTREE_RAM_H

#include <stddef.h>
#include "btree.h"

typedef struct {
    BTreeNode *nodes;
    uint32_t root_page;
    uint32_t next_page;
    uint32_t capacity;
    size_t count;
} BTreeRam;

typedef int (*BTreeRamVisitFn)(const char *key, int value, void *context);

void btree_ram_init(BTreeRam *tree);
int btree_ram_set(BTreeRam *tree, const char *key, int value);
int btree_ram_get(const BTreeRam *tree, const char *key, int *value);
int btree_ram_foreach(const BTreeRam *tree, BTreeRamVisitFn visit, void *context);
void btree_ram_free(BTreeRam *tree);

#endif
