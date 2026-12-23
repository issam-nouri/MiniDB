#include <stdio.h>
#include <errno.h>

#ifdef _WIN32

#include <direct.h>
#define make_backup_dir(p) _mkdir(p)

#else

#include <sys/stat.h>
#define make_backup_dir(p) mkdir(p, 0700)

#endif


#include "storage.h"

#include "storage_linear.h"
#include "storage_hashmap.h"
#include "storage_btree.h"
#include "btree_ram.h"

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
    }

    initialized = 0;
}

/* Parcourir les donnees selon le moteur actif */
int storage_foreach(
    StorageVisitFn visit,
    void *context
)
{
    if (!initialized || !visit)
        return 0;

    switch (active_mode)
    {
        case STORAGE_BTREE_RAM:
            return btree_ram_foreach(
                &ram,
                visit,
                context
            );

        case STORAGE_LINEAR:
        case STORAGE_HASHMAP:
        case STORAGE_BTREE:
            return storage_log_foreach(
                visit,
                context
            );

        default:
            return 0;
    }
}

/* Reinitialiser le moteur de stockage */
int storage_clear(void)
{
    if (!initialized)
        return 0;

    /* Cas du B-tree RAM */
    if (active_mode == STORAGE_BTREE_RAM)
    {
        btree_ram_free(&ram);
        btree_ram_init(&ram);

        return 1;
    }

    /* Verification du moteur */
    if (active_mode != STORAGE_LINEAR &&
        active_mode != STORAGE_HASHMAP &&
        active_mode != STORAGE_BTREE)
    {
        return 0;
    }

    /* Memoriser le moteur actif */
    StorageMode mode = active_mode;

    char dir[64];
    char backup[3][96];

    const char *files[] = {
        "data/data.log",
        "data/index.btree",
        "data/index.btree.tmp"
    };

    int moved[3] = {0};

    /* Creer un dossier de sauvegarde unique */
    for (unsigned i = 1; ; i++)
    {
        snprintf(dir, sizeof(dir),
                 "data/backup_%u", i);

        if (make_backup_dir(dir) == 0)
            break;

        if (errno != EEXIST || i >= 10000)
            return 0;
    }

    printf("Sauvegarde : %s\n", dir);

    /* Fermer le stockage */
    storage_close();

    /* Deplacer les anciens fichiers */
    int i;

    for (i = 0; i < 3; i++)
    {
        snprintf(backup[i], sizeof(backup[i]),
                 "%s/%s", dir, files[i] + 5);

        if (rename(files[i], backup[i]) == 0)
        {
            moved[i] = 1;
        }
        else if (errno != ENOENT)
        {
            break;
        }
    }

    int ok = 1;

    /* Reinitialisation du stockage */
    if (i == 3)
    {
        FILE *f = fopen(files[0], "wbx");

        if (f && fclose(f) == 0 &&
            storage_init(mode))
        {
            return 1;
        }

        /* Nettoyer les nouveaux fichiers
           si la reinitialisation echoue */
        if (!f)
        {
            ok = 0;
        }
        else
        {
            for (int j = 0; j < 3; j++)
            {
                if (remove(files[j]) &&
                    errno != ENOENT)
                {
                    ok = 0;
                }
            }
        }
    }

    /* Restaurer les anciennes donnees */
    for (int j = i - 1; j >= 0; j--)
    {
        if (moved[j] &&
            rename(backup[j], files[j]))
        {
            ok = 0;
        }
    }

    if (!ok || !storage_init(mode))
    {
        fprintf(stderr,
                "Verifier la sauvegarde %s\n",
                dir);
    }

    return 0;
}

