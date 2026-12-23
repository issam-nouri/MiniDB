#ifndef STORAGE_H
#define STORAGE_H

typedef enum
{
    STORAGE_LINEAR,
    STORAGE_HASHMAP,
    STORAGE_BTREE,
    STORAGE_BTREE_RAM
} StorageMode;

int storage_init(StorageMode mode);

int storage_set(const char *key, int value);

int storage_get(const char *key, int *value);

void storage_close(void);

/* Fonction de visite des donnees */
typedef int (*StorageVisitFn)(
    const char *key,
    int value,
    void *context
);

/* Parcourir toutes les donnees visibles */
int storage_foreach(
    StorageVisitFn visit,
    void *context
);

/* Reinitialiser le stockage actif */
int storage_clear(void);

#endif