
#ifndef STORAGE_BTREE_H
#define STORAGE_BTREE_H

#include "storage.h"
#include "btree_ram.h"

int storage_btree_init(void);

int storage_btree_set(
    const char *key,
    int value
);

int storage_btree_get(
    const char *key,
    int *value
);

void storage_btree_close(void);

/* Parcourir les dernieres valeurs de data.log */
int storage_log_foreach(
    StorageVisitFn visit,
    void *context
);

#endif
