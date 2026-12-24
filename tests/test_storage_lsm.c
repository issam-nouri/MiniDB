#define _XOPEN_SOURCE 700
#include "storage_lsm.h"
#include <string.h>
#include "storage.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

/* Verifier les donnees exportees */
static int check_export(const char *key, int value, void *context)
{
    int *count = context;

    if (*count == 0)
    {
        assert(strcmp(key, "nabila") == 0);
        assert(value == 500);
    }
    else if (*count == 1)
    {
        assert(strcmp(key, "zineb") == 0);
        assert(value == 200);
    }
    else
    {
        return 0;
    }

    (*count)++;
    return 1;
}


int main(void)
{
    char test_dir[] = "/tmp/minidb-storage-lsm-XXXXXX";
    int value;
    struct stat info;

    /* Creer un dossier de test separe */
    assert(mkdtemp(test_dir) != NULL);
    assert(chdir(test_dir) == 0);

    /* Initialisation du moteur LSM */
    assert(storage_init(STORAGE_LSM));

    /* Verifier la creation des dossiers */
    assert(stat("data", &info) == 0);
    assert(S_ISDIR(info.st_mode));
    assert(stat("data/sstables", &info) == 0);
    assert(S_ISDIR(info.st_mode));

    /* Insertion */
    assert(storage_set("nabila", 100));
    assert(storage_set("zineb", 200));
    assert(storage_set("ali", 300));

    /* Recherche */
    assert(storage_get("nabila", &value));
    assert(value == 100);

    /* Mise a jour */
    assert(storage_set("nabila", 500));
    assert(storage_get("nabila", &value));
    assert(value == 500);

    /* Suppression */
    assert(storage_delete("ali"));
    assert(!storage_get("ali", &value));

    /* Cle inexistante */
    assert(!storage_get("salim", &value));

    /* Fermer et redemarrer le moteur */
    storage_close();
    assert(storage_init(STORAGE_LSM));

    /* Verifier la recuperation depuis le WAL */
    assert(storage_get("nabila", &value));
    assert(value == 500);

    assert(storage_get("zineb", &value));
    assert(value == 200);

    assert(!storage_get("ali", &value));

    /* Verifier l'export des donnees */
    int count = 0;

    assert(storage_lsm_foreach(check_export, &count));
    assert(count == 2);
    /* Reinsertion apres suppression */
    assert(storage_set("ali", 400));
    assert(storage_get("ali", &value));
    assert(value == 400);

    storage_close();

    printf("Tous les tests du stockage LSM sont passes.\n");
    printf("Dossier de test : %s\n", test_dir);

    return 0;
}