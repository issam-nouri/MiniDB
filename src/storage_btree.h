
#ifndef STORAGE_BTREE_H
#define STORAGE_BTREE_H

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

#endif
