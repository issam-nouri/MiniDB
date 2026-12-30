#include "storage.h"
#include "storage_linear.h"
#include "storage_hashmap.h"
#include "storage_btree.h"
#include "btree_ram.h"
#include "storage_lsm.h"

static StorageMode active_mode = STORAGE_LINEAR;

static int initialized = 0;

static BTreeRam ram;

/* Initialisation du moteur */
int storage_init(StorageMode mode)
{
    if (initialized)
        return 0;

    int ok = 0;

    switch (mode)
    {
        case STORAGE_LINEAR:
            ok = 1;
            break;

        case STORAGE_HASHMAP:
            ok = storage_hashmap_init();
            break;

        case STORAGE_BTREE:
            ok = storage_btree_init();
            break;

        case STORAGE_BTREE_RAM:
            btree_ram_init(&ram);
            ok = 1;
            break;
        case STORAGE_LSM:
            ok = storage_lsm_init();
            break;
        default:
            return 0;
    }

    if (!ok)
        return 0;

    active_mode = mode;
    initialized = 1;

    return 1;
}

/* SET */
int storage_set(const char *key, int value)
{
    if (!initialized)
        return 0;

    switch (active_mode)
    {
        case STORAGE_LINEAR:
            return storage_linear_set(key, value);

        case STORAGE_HASHMAP:
            return storage_hashmap_set(key, value);

        case STORAGE_BTREE:
            return storage_btree_set(key, value);

        case STORAGE_BTREE_RAM:
            return btree_ram_set(&ram, key, value);

        case STORAGE_LSM:
            return storage_lsm_set(key, value);

        default:
            return 0;
    }
}

/* GET */
int storage_get(const char *key, int *value)
{
    if (!initialized)
        return 0;

    switch (active_mode)
    {
        case STORAGE_LINEAR:
            return storage_linear_get(key, value);

        case STORAGE_HASHMAP:
            return storage_hashmap_get(key, value);

        case STORAGE_BTREE:
            return storage_btree_get(key, value);

        case STORAGE_BTREE_RAM:
            return btree_ram_get(&ram, key, value);
        case STORAGE_LSM:
            return storage_lsm_get(key, value);
        default:
            return 0;
    }
}


int storage_delete(const char *key)
{
    if (!initialized)
        return 0;

    switch (active_mode)
    {
        case STORAGE_LSM:
            return storage_lsm_delete(key);

        default:
            return 0;
    }
}

/* Fermeture du moteur */
void storage_close(void)
{
    if (!initialized)
        return;

    switch (active_mode)
    {
        case STORAGE_LINEAR:
            break;

        case STORAGE_HASHMAP:
            storage_hashmap_close();
            break;

        case STORAGE_BTREE:
            storage_btree_close();
            break;

        case STORAGE_BTREE_RAM:
            btree_ram_free(&ram);
            break;
        case STORAGE_LSM:
            storage_lsm_close();
            break;
    }

    initialized = 0;
}
