#define _XOPEN_SOURCE 700

#include "lsm_tree.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <direct.h>
#define create_dir(path) _mkdir(path)
#define change_dir(path) _chdir(path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define create_dir(path) mkdir(path, 0700)
#define change_dir(path) chdir(path)
#endif

int main(void)
{
    /* creer un dossier de test */
    char dir[512];

#ifdef _WIN32
    snprintf(dir, sizeof(dir), "%s\\minidb-auto-XXXXXX", getenv("TEMP"));
#else
    snprintf(dir, sizeof(dir), "/tmp/minidb-auto-XXXXXX");
#endif

    assert(mkdtemp(dir) != NULL);
    assert(change_dir(dir) == 0);
    assert(create_dir("data") == 0);
    assert(create_dir("data/sstables") == 0);

    LSMTree tree;
    int value;
    char key[50];

    assert(lsm_tree_init(&tree));

    /* ajouter 99 cles */
    assert(lsm_tree_set(&tree, "Nabila", 20));

    for (int i = 0; i < 98; i++)
    {
        snprintf(key, sizeof(key), "Ali%03d", i);
        assert(lsm_tree_set(&tree, key, i));
    }

    /* pas encore de flush */
    assert(tree.memtable.count == 99);

    /* la 100eme cle declenche le flush */
    assert(lsm_tree_set(&tree, "Omaima", 30));
    assert(tree.memtable.count == 0);

    /* verifier les donnees sur disque */
    assert(lsm_tree_get(&tree, "Nabila", &value));
    assert(value == 20);

    assert(lsm_tree_get(&tree, "Omaima", &value));
    assert(value == 30);

    /* tester le flush automatique avec delete */
    for (int i = 0; i < 99; i++)
    {
        snprintf(key, sizeof(key), "cle%03d", i);
        assert(lsm_tree_set(&tree, key, i));
    }

    assert(tree.memtable.count == 99);

    /* le tombstone est la 100eme entree */
    assert(lsm_tree_delete(&tree, "Nabila"));
    assert(tree.memtable.count == 0);
    assert(!lsm_tree_get(&tree, "Nabila", &value));

    /* verifier apres redemarrage */
    lsm_tree_close(&tree);
    assert(lsm_tree_init(&tree));

    assert(!lsm_tree_get(&tree, "Nabila", &value));
    assert(lsm_tree_get(&tree, "Omaima", &value));
    assert(value == 30);

    lsm_tree_close(&tree);

    printf("Tous les tests du flush automatique sont passes.\n");

    return 0;
}