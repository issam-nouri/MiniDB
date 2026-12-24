#include "storage_lsm.h"
#include "lsm_tree.h"
#include <stdio.h>
#include <errno.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#endif
static LSMTree tree;
/* Creer un dossier s'il n'existe pas */
static int create_directory(const char *path)
{
#ifdef _WIN32
    int result = _mkdir(path);
#else
    int result = mkdir(path, 0755);
#endif

    if (result == 0)
        return 1;

    if (errno == EEXIST)
    {
        struct stat info;
        return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
    }

    perror(path);
    return 0;
}

/* Initialiser le moteur LSM-Tree */
int storage_lsm_init(void)
{
    if (!create_directory("data"))
        return 0;

    if (!create_directory(LSM_SSTABLE_DIR))
        return 0;

    return lsm_tree_init(&tree);
}

/* Inserer ou modifier une valeur */
int storage_lsm_set(const char *key, int value)
{
    return lsm_tree_set(&tree, key, value);
}

/* Rechercher une cle */
int storage_lsm_get(const char *key, int *value)
{
    return lsm_tree_get(&tree, key, value);
}

/* Supprimer une cle */
int storage_lsm_delete(const char *key)
{
    return lsm_tree_delete(&tree, key);
}


/* Parcourir les donnees pour le snapshot */
int storage_lsm_foreach(int (*visit)(const char *key, int value, void *context), void *context)
{
    return lsm_tree_foreach(&tree, visit, context);
}

/* Fermer le moteur */
void storage_lsm_close(void)
{
    lsm_tree_close(&tree);
}