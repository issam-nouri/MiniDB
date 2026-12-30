#include "lsm_tree.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define create_dir(path) _mkdir(path)
#define change_dir(path) _chdir(path)
#else
#include <unistd.h>
#define create_dir(path) mkdir(path, 0700)
#define change_dir(path) chdir(path)
#endif
#include <errno.h>

int main(void)
{
    LSMTree tree;
    int value;
    char dir[100];

    /* Creer un dossier de test unique */
    unsigned int i = 0;

    do
    {
        snprintf(dir, sizeof(dir),
                 "test_sstable_id_%u", i++);

        if (create_dir(dir) == 0)
            break;

        if (errno != EEXIST)
        {
            perror("Erreur creation dossier");
            return 1;
        }

    } while (1);

    /* Entrer dans le dossier de test */
    if (change_dir(dir) != 0)
        return 1;

    /* Creer les dossiers de stockage */
    if (create_dir("data") != 0 ||
        create_dir("data/sstables") != 0)
        return 1;

    /* Initialiser le LSM Tree */
    if (!lsm_tree_init(&tree))
        return 1;
    /* Creer la premiere SSTable */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));

    /* Creer la deuxieme SSTable */
    assert(lsm_tree_set(&tree, "A", 20));
    assert(lsm_tree_flush(&tree));

    /* Creer la troisieme SSTable */
    assert(lsm_tree_set(&tree, "A", 30));
    assert(lsm_tree_flush(&tree));

        /* Verifier l'existence des trois SSTables */
    struct stat info;

    assert(stat("data/sstables/sst_000001.sst", &info) == 0);
    assert(stat("data/sstables/sst_000002.sst", &info) == 0);
    assert(stat("data/sstables/sst_000003.sst", &info) == 0);

    /* Verifier la derniere valeur de A */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 30);

    /* Supprimer la deuxieme SSTable */
    assert(remove("data/sstables/sst_000002.sst") == 0);

    /* Verifier que la suppression a fonctionne */
    assert(stat("data/sstables/sst_000002.sst", &info) == -1);
    assert(errno == ENOENT);

        /* Inserer une nouvelle valeur */
    assert(lsm_tree_set(&tree, "A", 40));
    assert(lsm_tree_flush(&tree));

    /* Verifier la creation de la SSTable 4 */
    assert(stat("data/sstables/sst_000004.sst", &info) == 0);

    /* Verifier que le numero 2 n'est pas reutilise */
    assert(stat("data/sstables/sst_000002.sst", &info) == -1);
    assert(errno == ENOENT);

    /* Verifier que GET retourne la derniere valeur */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 40);

    /* Liberer la memoire */
    lsm_tree_close(&tree);

    printf("Test de numerotation des SSTables reussi.\n");
    return 0;
}