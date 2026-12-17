#define _XOPEN_SOURCE 700

#include "lsm_tree.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    /* creer un dossier pour les tests */
    char dir[] = "/tmp/minidb-delete-XXXXXX";

    assert(mkdtemp(dir) != NULL);
    assert(chdir(dir) == 0);
    assert(mkdir("data", 0700) == 0);
    assert(mkdir("data/sstables", 0700) == 0);

    LSMTree tree;
    int value;

    assert(lsm_tree_init(&tree));

    /* 1. ajouter des cles */
    assert(lsm_tree_set(&tree, "Nabila", 20));
    assert(lsm_tree_set(&tree, "Ali", 30));
    assert(lsm_tree_set(&tree, "Omaima", 25));

    /* 2. enregistrer les donnees sur disque */
    assert(lsm_tree_flush(&tree));

    /* 3. supprimer nabila */
    assert(lsm_tree_delete(&tree, "Nabila"));
    assert(!lsm_tree_get(&tree, "Nabila", &value));

    /* les autres cles existent toujours */
    assert(lsm_tree_get(&tree, "Ali", &value));
    assert(value == 30);

    /* 4. tester le recovery du wal */
    lsm_tree_close(&tree);
    assert(lsm_tree_init(&tree));

    assert(!lsm_tree_get(&tree, "Nabila", &value));

    /* 5. enregistrer le tombstone dans une sstable */
    assert(lsm_tree_flush(&tree));
    assert(!lsm_tree_get(&tree, "Nabila", &value));

    /* 6. tester apres un nouveau demarrage */
    lsm_tree_close(&tree);
    assert(lsm_tree_init(&tree));

    assert(!lsm_tree_get(&tree, "Nabila", &value));
    assert(lsm_tree_get(&tree, "Omaima", &value));
    assert(value == 25);

    /* 7. ajouter nabila de nouveau */
    assert(lsm_tree_set(&tree, "Nabila", 40));
    assert(lsm_tree_get(&tree, "Nabila", &value));
    assert(value == 40);

    assert(lsm_tree_flush(&tree));

    lsm_tree_close(&tree);
    assert(lsm_tree_init(&tree));

    assert(lsm_tree_get(&tree, "Nabila", &value));
    assert(value == 40);

    lsm_tree_close(&tree);

    printf("Tous les tests DELETE sont passes.\n");

    return 0;
}