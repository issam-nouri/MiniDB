#include "lsm_tree.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>

#ifdef _WIN32
#include <direct.h>
#define create_dir(path) _mkdir(path)
#define change_dir(path) _chdir(path)
#else
#include <unistd.h>
#define create_dir(path) mkdir(path, 0700)
#define change_dir(path) chdir(path)
#endif

/* Creer un environnement de test isole */
static void setup_test_env(void)
{
    char dir[100];
    unsigned int i = 0;

    /* Creer un dossier unique */
    while (1)
    {
        snprintf(dir, sizeof(dir),
                 "test_auto_compaction_%u", i++);

        if (create_dir(dir) == 0)
            break;

        if (errno != EEXIST)
        {
            perror("Erreur creation dossier de test");
            exit(EXIT_FAILURE);
        }
    }

    /* Entrer dans le dossier de test */
    if (change_dir(dir) != 0)
    {
        perror("Erreur changement de dossier");
        exit(EXIT_FAILURE);
    }

    /* Creer les dossiers de stockage */
    if (create_dir("data") != 0 ||
        create_dir("data/sstables") != 0)
    {
        perror("Erreur creation dossiers de stockage");
        exit(EXIT_FAILURE);
    }
}

/* Revenir au dossier principal apres chaque test */
static void teardown_test_env(void)
{
    if (change_dir("..") != 0)
    {
        perror("Erreur retour au dossier principal");
        exit(EXIT_FAILURE);
    }
}

/* Compter le nombre de SSTables */
static int count_sstables(void)
{
    DIR *dir = opendir(LSM_SSTABLE_DIR);

    if (dir == NULL)
    {
        perror("Erreur ouverture dossier SSTables");
        return -1;
    }

    int count = 0;

    while (1)
    {
        errno = 0;
        struct dirent *entry = readdir(dir);

        if (entry == NULL)
        {
            if (errno != 0)
                count = -1;

            break;
        }

        const char *name = entry->d_name;

        /* Verifier le format sst_XXXXXX.sst */
        if (strlen(name) == 14 &&
            strncmp(name, "sst_", 4) == 0 &&
            strspn(name + 4, "0123456789") == 6 &&
            strcmp(name + 10, ".sst") == 0 &&
            strcmp(name, "sst_000000.sst") != 0)
        {
            count++;
        }
    }

    if (closedir(dir) != 0)
        return -1;

    return count;
}

/* TC01 : Aucune compaction avant le seuil */
static void test_before_threshold(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;

    assert(lsm_tree_init(&tree));

    /* Act : premier flush */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));
    assert(count_sstables() == 1);

    /* Deuxieme flush */
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));
    assert(count_sstables() == 2);

    /* Troisieme flush */
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_flush(&tree));

    /* Assert */
    assert(count_sstables() == 3);

    /* Verifier les donnees */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 10);

    assert(lsm_tree_get(&tree, "B", &value));
    assert(value == 20);

    assert(lsm_tree_get(&tree, "C", &value));
    assert(value == 30);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC01 - Aucune compaction avant le seuil : PASSED\n");
}

/* TC02 : Compaction automatique au seuil */
static void test_at_threshold(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable */
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));

    /* Troisieme SSTable */
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);

    /* Act : quatrieme flush */
    assert(lsm_tree_set(&tree, "D", 40));
    assert(lsm_tree_flush(&tree));

    /* Assert : compaction automatique */
    assert(count_sstables() == 1);

    /* Verifier la nouvelle SSTable */
    assert(stat("data/sstables/sst_000005.sst", &info) == 0);

    /* Verifier toutes les donnees */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 10);

    assert(lsm_tree_get(&tree, "B", &value));
    assert(value == 20);

    assert(lsm_tree_get(&tree, "C", &value));
    assert(value == 30);

    assert(lsm_tree_get(&tree, "D", &value));
    assert(value == 40);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC02 - Compaction automatique au seuil : PASSED\n");
}

/* TC03 : Compactions automatiques successives */
static void test_multiple_compactions(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;
    struct stat info;
    char key[10];

    assert(lsm_tree_init(&tree));

    /* Act : effectuer 7 flushs successifs */
    for (int i = 1; i <= 7; i++)
    {
        snprintf(key, sizeof(key), "K%d", i);

        assert(lsm_tree_set(&tree, key, i * 10));
        assert(lsm_tree_flush(&tree));

        /* Verifier la premiere compaction */
        if (i == 4)
        {
            assert(count_sstables() == 1);
            assert(stat("data/sstables/sst_000005.sst",
                        &info) == 0);
        }
    }

    /* Assert : verifier la deuxieme compaction */
    assert(count_sstables() == 1);

    assert(stat("data/sstables/sst_000009.sst",
                &info) == 0);

    /* Verifier toutes les donnees */
    for (int i = 1; i <= 7; i++)
    {
        snprintf(key, sizeof(key), "K%d", i);

        assert(lsm_tree_get(&tree, key, &value));
        assert(value == i * 10);
    }

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC03 - Compactions successives : PASSED\n");
}

/* TC04 : Compaction automatique avec cles dupliquees */
static void test_auto_duplicate_keys(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable */
    assert(lsm_tree_set(&tree, "A", 50));
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_flush(&tree));

    /* Troisieme SSTable */
    assert(lsm_tree_set(&tree, "A", 80));
    assert(lsm_tree_set(&tree, "B", 60));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);

    /* Act : declencher la compaction automatique */
    assert(lsm_tree_set(&tree, "A", 100));
    assert(lsm_tree_set(&tree, "D", 40));
    assert(lsm_tree_flush(&tree));

    /* Assert */
    assert(count_sstables() == 1);

    /* Verifier les dernieres valeurs */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 100);

    assert(lsm_tree_get(&tree, "B", &value));
    assert(value == 60);

    assert(lsm_tree_get(&tree, "C", &value));
    assert(value == 30);

    assert(lsm_tree_get(&tree, "D", &value));
    assert(value == 40);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC04 - Compaction automatique cles dupliquees : PASSED\n");
}

/* TC05 : Compaction automatique avec tombstones */
static void test_auto_tombstone(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable */
    assert(lsm_tree_set(&tree, "A", 50));
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_flush(&tree));

    /* Troisieme SSTable : suppression de A */
    assert(lsm_tree_delete(&tree, "A"));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);
    assert(!lsm_tree_get(&tree, "A", &value));

    /* Act : quatrieme flush et suppression de B */
    assert(lsm_tree_delete(&tree, "B"));
    assert(lsm_tree_set(&tree, "D", 40));
    assert(lsm_tree_flush(&tree));

    /* Assert */
    assert(count_sstables() == 1);

    /* Les cles supprimees doivent rester absentes */
    assert(!lsm_tree_get(&tree, "A", &value));
    assert(!lsm_tree_get(&tree, "B", &value));

    /* Les autres cles doivent etre conservees */
    assert(lsm_tree_get(&tree, "C", &value));
    assert(value == 30);

    assert(lsm_tree_get(&tree, "D", &value));
    assert(value == 40);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC05 - Compaction automatique tombstones : PASSED\n");
}

/* TC06 : Persistance apres compaction automatique */
static void test_auto_recovery(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable */
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_flush(&tree));

    /* Troisieme SSTable */
    assert(lsm_tree_set(&tree, "A", 100));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);

    /* Act : declencher la compaction automatique */
    assert(lsm_tree_delete(&tree, "B"));
    assert(lsm_tree_set(&tree, "D", 40));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 1);

    /* Simuler un redemarrage */
    lsm_tree_close(&tree);

    LSMTree reopened;
    assert(lsm_tree_init(&reopened));

    /* Assert : verifier la persistance */
    assert(count_sstables() == 1);
    assert(reopened.memtable.count == 0);

    /* Verifier les donnees conservees */
    assert(lsm_tree_get(&reopened, "A", &value));
    assert(value == 100);

    assert(lsm_tree_get(&reopened, "C", &value));
    assert(value == 30);

    assert(lsm_tree_get(&reopened, "D", &value));
    assert(value == 40);

    /* Verifier que B reste supprimee */
    assert(!lsm_tree_get(&reopened, "B", &value));

    /* Cleanup */
    lsm_tree_close(&reopened);
    teardown_test_env();

    printf("TC06 - Persistance apres compaction automatique : PASSED\n");
}

/* TC07 : Integration auto-flush et auto-compaction */
static void test_auto_flush_and_compaction(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;
    char key[50];
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Act : inserer 400 cles distinctes */
    for (int i = 1; i <= 400; i++)
    {
        snprintf(key, sizeof(key), "K%03d", i);

        assert(lsm_tree_set(&tree, key, i * 10));

        /* Avant le premier auto-flush */
        if (i == 99)
        {
            assert(tree.memtable.count == 99);
            assert(count_sstables() == 0);
        }

        /* Premier auto-flush */
        if (i == 100)
        {
            assert(tree.memtable.count == 0);
            assert(count_sstables() == 1);
        }

        /* Deuxieme auto-flush */
        if (i == 200)
        {
            assert(tree.memtable.count == 0);
            assert(count_sstables() == 2);
        }

        /* Troisieme auto-flush */
        if (i == 300)
        {
            assert(tree.memtable.count == 0);
            assert(count_sstables() == 3);
        }

        /* Avant la compaction automatique */
        if (i == 399)
        {
            assert(tree.memtable.count == 99);
            assert(count_sstables() == 3);
        }
    }

    /* Assert : auto-compaction apres 400 insertions */
    assert(tree.memtable.count == 0);
    assert(count_sstables() == 1);

    assert(stat("data/sstables/sst_000005.sst",
                &info) == 0);

    /* Verifier les 400 cles */
    for (int i = 1; i <= 400; i++)
    {
        snprintf(key, sizeof(key), "K%03d", i);

        assert(lsm_tree_get(&tree, key, &value));
        assert(value == i * 10);
    }

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC07 - Auto-flush et auto-compaction : PASSED\n");
}


/* Execution des tests de compaction automatique */
int main(void)
{
    printf("========================================\n");
    printf("    TESTS LSM TREE AUTO-COMPACTION      \n");
    printf("========================================\n\n");

    test_before_threshold();
    test_at_threshold();
    test_multiple_compactions();
    test_auto_duplicate_keys();
    test_auto_tombstone();
    test_auto_recovery();
    test_auto_flush_and_compaction();

    printf("\n========================================\n");
    printf("Tous les tests de compaction automatique sont passes.\n");
    printf("7/7 tests PASSED\n");
    printf("========================================\n");

    return 0;
}