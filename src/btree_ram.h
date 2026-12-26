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

/* API commune : cles visibles, 1 = continuer, 0 = arreter */
typedef int (*BTreeRamVisitFn)(const char *key, int value, void *context);

/* API LSM : inclut les marqueurs de suppression */
typedef int (*BTreeRamVisitRawFn)(const char *key, int value, int deleted, void *context);

void btree_ram_init(BTreeRam *tree);
int btree_ram_set(BTreeRam *tree, const char *key, int value);

int btree_ram_delete(BTreeRam *tree, const char *key);

int btree_ram_get(const BTreeRam *tree, const char *key, int *value);

/* 0 = absente, 1 = trouvee, 2 = supprimee */
int btree_ram_get_status(const BTreeRam *tree, const char *key, int *value);

int btree_ram_foreach(const BTreeRam *tree, BTreeRamVisitFn visit, void *context);

int btree_ram_foreach_raw(const BTreeRam *tree, BTreeRamVisitRawFn visit, void *context);

void btree_ram_free(BTreeRam *tree);

#endif
