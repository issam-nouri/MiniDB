
#define _XOPEN_SOURCE 700

#include "lsm_tree.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
    #include <direct.h>
    #define MAKE_DIR(path) _mkdir(path)
#else
    #include <sys/stat.h>
    #define MAKE_DIR(path) mkdir(path, 0700)
#endif

int main(void)
{
/* Creer un environnement de test separe */
char test_dir[100];
unsigned int i = 0;

while (1)
{
    snprintf(test_dir, sizeof(test_dir),
             "test_lsm_tree_%u", i++);

    if (MAKE_DIR(test_dir) == 0)
        break;

    if (errno != EEXIST)
    {
        perror("Erreur creation dossier de test");
        return 1;
    }
}

     assert(chdir(test_dir) == 0);
     assert(MAKE_DIR("data") == 0);
    assert(MAKE_DIR("data/sstables") == 0);

    LSMTree tree;
    int value;

    /* 1. Initialisation */
    assert(lsm_tree_init(&tree));

    /* 2. Insertion */
    assert(lsm_tree_set(&tree, "Charlie", 30));
    assert(lsm_tree_set(&tree, "Alice", 20));
    assert(lsm_tree_set(&tree, "Bob", 25));

    /* 3. Recherche */
    assert(lsm_tree_get(&tree, "Alice", &value));
    assert(value == 20);

    /* 4. Mise a jour */
    assert(lsm_tree_set(&tree, "Alice", 21));
    assert(lsm_tree_get(&tree, "Alice", &value));
    assert(value == 21);
    assert(tree.memtable.count == 3);

    /* 5. Fermeture et recovery depuis le WAL */
    lsm_tree_close(&tree);
    assert(lsm_tree_init(&tree));

    assert(lsm_tree_get(&tree, "Alice", &value));
    assert(value == 21);

    /* 6. Flush vers une SSTable */
    assert(lsm_tree_flush(&tree));
    assert(tree.memtable.count == 0);


    /* Verifier que le WAL est vide apres le flush */
    FILE *wal = fopen("data/lsm.wal", "rb");
    assert(wal != NULL);

    assert(fseek(wal, 0, SEEK_END) == 0);
    assert(ftell(wal) == 0);
    assert(fclose(wal) == 0);

    /* Simuler un redemarrage de MiniDB */
    lsm_tree_close(&tree);
    assert(lsm_tree_init(&tree));

    /* La MemTable doit rester vide apres recovery */
    assert(tree.memtable.count == 0);

    /* Les donnees doivent toujours exister dans la SSTable */
    assert(lsm_tree_get(&tree, "Alice", &value));
    assert(value == 21);

    assert(lsm_tree_get(&tree, "Bob", &value));
    assert(value == 25);
    /* 7. Recherche depuis la SSTable */
    assert(lsm_tree_get(&tree, "Bob", &value));
    assert(value == 25);

    /* 8. Verifier que la SSTable est triee */
    FILE *file = fopen("data/sstables/sst_000001.sst", "r");
    assert(file != NULL);

    char line[100];

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Alice 21\n") == 0);

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Bob 25\n") == 0);

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Charlie 30\n") == 0);

    assert(fgets(line, sizeof(line), file) == NULL);
    assert(fclose(file) == 0);

    /* 9. Une nouvelle ecriture apres le flush */
    assert(lsm_tree_set(&tree, "Alice", 40));
    assert(lsm_tree_get(&tree, "Alice", &value));
    assert(value == 40);

    lsm_tree_close(&tree);

    printf("Tous les tests LSM-Tree sont passes.\n");
    printf("Dossier de test : %s\n", test_dir);

    return 0;
}
