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
                 "test_compaction_%u", i++);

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

/* TC01 : Compaction d'une base vide */
static void test_empty(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;

    assert(lsm_tree_init(&tree));
    assert(count_sstables() == 0);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 0);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC01 - Compaction base vide : PASSED\n");
}

/* TC02 : Compaction avec une seule SSTable */
static void test_single(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;
    struct stat info;

    assert(lsm_tree_init(&tree));

    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 1);
    assert(stat("data/sstables/sst_000001.sst", &info) == 0);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 1);
    assert(stat("data/sstables/sst_000001.sst", &info) == 0);

    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 10);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC02 - Compaction une seule SSTable : PASSED\n");
}

/* TC03 : Fusion de trois SSTables */
static void test_merge(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Creer la premiere SSTable */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));

    /* Creer la deuxieme SSTable */
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));

    /* Creer la troisieme SSTable */
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 1);

    /* Verifier la nouvelle SSTable */
    assert(stat("data/sstables/sst_000004.sst", &info) == 0);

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

    printf("TC03 - Fusion de trois SSTables : PASSED\n");
}

/* TC04 : Gestion des cles dupliquees */
static void test_duplicate_keys(void)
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
    assert(lsm_tree_set(&tree, "A", 100));
    assert(lsm_tree_set(&tree, "B", 80));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 1);

    /* Verifier les valeurs les plus recentes */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 100);

    assert(lsm_tree_get(&tree, "B", &value));
    assert(value == 80);

    assert(lsm_tree_get(&tree, "C", &value));
    assert(value == 30);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC04 - Gestion des cles dupliquees : PASSED\n");
}

/* TC05 : Gestion des tombstones */
static void test_tombstone(void)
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

    /* Deuxieme SSTable : suppression de A */
    assert(lsm_tree_delete(&tree, "A"));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 2);

    /* Verifier que A est deja supprimee */
    assert(!lsm_tree_get(&tree, "A", &value));

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 1);

    /* A doit rester supprimee */
    assert(!lsm_tree_get(&tree, "A", &value));

    /* B doit toujours exister */
    assert(lsm_tree_get(&tree, "B", &value));
    assert(value == 20);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC05 - Gestion des tombstones : PASSED\n");
}

/* TC06 : Suppression puis reinsertion */
static void test_reinsertion(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    int value;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable : insertion */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable : suppression */
    assert(lsm_tree_delete(&tree, "A"));
    assert(lsm_tree_flush(&tree));

    assert(!lsm_tree_get(&tree, "A", &value));

    /* Troisieme SSTable : reinsertion */
    assert(lsm_tree_set(&tree, "A", 100));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 3);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 1);

    /* Verifier la nouvelle valeur */
    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 100);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC06 - Suppression puis reinsertion : PASSED\n");
}

/* TC07 : Persistance apres redemarrage */
static void test_recovery(void)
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

    assert(count_sstables() == 2);

    /* Act : compaction */
    assert(lsm_tree_compact(&tree));
    assert(count_sstables() == 1);

    /* Simuler un redemarrage */
    lsm_tree_close(&tree);

    LSMTree reopened;
    assert(lsm_tree_init(&reopened));

    /* Assert : verifier la persistance */
    assert(count_sstables() == 1);

    assert(lsm_tree_get(&reopened, "A", &value));
    assert(value == 50);

    assert(lsm_tree_get(&reopened, "B", &value));
    assert(value == 20);

    assert(lsm_tree_get(&reopened, "C", &value));
    assert(value == 30);

    /* Cleanup */
    lsm_tree_close(&reopened);
    teardown_test_env();

    printf("TC07 - Persistance apres redemarrage : PASSED\n");
}

/* TC08 : Preservation de la MemTable et du WAL */
static void test_memtable_wal(void)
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

    /* Ajouter des donnees sans flush */
    assert(lsm_tree_set(&tree, "C", 30));
    assert(lsm_tree_set(&tree, "A", 100));

    assert(count_sstables() == 2);
    assert(tree.memtable.count == 2);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert */
    assert(result == 1);
    assert(count_sstables() == 1);

    /* Verifier la MemTable */
    assert(tree.memtable.count == 2);

    assert(lsm_tree_get(&tree, "C", &value));
    assert(value == 30);

    assert(lsm_tree_get(&tree, "A", &value));
    assert(value == 100);

    /* Verifier que le WAL existe et reste non vide */
    assert(stat(LSM_WAL_PATH, &info) == 0);
    assert(info.st_size > 0);

    /* Simuler un redemarrage */
    lsm_tree_close(&tree);

    LSMTree reopened;
    assert(lsm_tree_init(&reopened));

    /* Verifier la recuperation depuis le WAL */
    assert(reopened.memtable.count == 2);

    assert(lsm_tree_get(&reopened, "C", &value));
    assert(value == 30);

    assert(lsm_tree_get(&reopened, "A", &value));
    assert(value == 100);

    assert(lsm_tree_get(&reopened, "B", &value));
    assert(value == 20);

    /* Cleanup */
    lsm_tree_close(&reopened);
    teardown_test_env();

    printf("TC08 - Preservation MemTable et WAL : PASSED\n");
}

/* TC09 : Gestion d'une SSTable corrompue */
static void test_corrupted_sstable(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable valide */
    assert(lsm_tree_set(&tree, "A", 10));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable valide */
    assert(lsm_tree_set(&tree, "B", 20));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 2);

    /* Simuler une corruption */
    FILE *file = fopen("data/sstables/sst_000002.sst", "w");

    assert(file != NULL);
    assert(fprintf(file, "B INVALID_VALUE\n") > 0);
    assert(fclose(file) == 0);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert : la compaction doit echouer */
    assert(result == 0);

    /* Les fichiers originaux doivent rester presents */
    assert(count_sstables() == 2);

    assert(stat("data/sstables/sst_000001.sst", &info) == 0);
    assert(stat("data/sstables/sst_000002.sst", &info) == 0);

    /* Aucune nouvelle SSTable ne doit etre creee */
    assert(stat("data/sstables/sst_000003.sst", &info) == -1);
    assert(errno == ENOENT);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC09 - SSTable corrompue : PASSED\n");
}

/* TC10 : Refuser une SSTable vide */
static void test_empty_sstable(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable valide */
    assert(lsm_tree_set(&tree, "Hajar", 10));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable valide */
    assert(lsm_tree_set(&tree, "Zaynab", 20));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 2);

    /* Simuler une SSTable vide */
    FILE *file = fopen("data/sstables/sst_000002.sst", "w");

    assert(file != NULL);
    assert(fclose(file) == 0);

    /* Verifier que le fichier est bien vide */
    assert(stat("data/sstables/sst_000002.sst", &info) == 0);
    assert(info.st_size == 0);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert : la compaction doit echouer */
    assert(result == 0);

    /* Les deux SSTables doivent rester presentes */
    assert(count_sstables() == 2);

    /* Verifier le contenu de la premiere SSTable */
    file = fopen("data/sstables/sst_000001.sst", "r");
    assert(file != NULL);

    char line[256];

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Hajar 10\n") == 0);
    assert(fgetc(file) == EOF);
    assert(!ferror(file));
    assert(fclose(file) == 0);

    /* La deuxieme SSTable doit rester vide */
    assert(stat("data/sstables/sst_000002.sst", &info) == 0);
    assert(info.st_size == 0);

    /* Aucune nouvelle SSTable ne doit etre creee */
    assert(stat("data/sstables/sst_000003.sst", &info) == -1);
    assert(errno == ENOENT);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC10 - SSTable vide : PASSED\n");
}

/* TC11 : Refuser les cles dupliquees dans une meme SSTable */
static void test_duplicate_key_in_sstable(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable valide */
    assert(lsm_tree_set(&tree, "Hajar", 10));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable valide */
    assert(lsm_tree_set(&tree, "Nabila", 90));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 2);

    /* Simuler une SSTable contenant une cle dupliquee */
    FILE *file = fopen("data/sstables/sst_000002.sst", "w");

    assert(file != NULL);
    assert(fprintf(file, "Nabila TOMBSTONE\nNabila 90\n") > 0);
    assert(fclose(file) == 0);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert : la compaction doit echouer */
    assert(result == 0);

    /* Les deux SSTables doivent rester presentes */
    assert(count_sstables() == 2);

    char line[256];

    /* Verifier le contenu de la premiere SSTable */
    file = fopen("data/sstables/sst_000001.sst", "r");

    assert(file != NULL);
    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Hajar 10\n") == 0);
    assert(fgetc(file) == EOF);
    assert(!ferror(file));
    assert(fclose(file) == 0);

    /* Verifier le contenu de la deuxieme SSTable */
    file = fopen("data/sstables/sst_000002.sst", "r");

    assert(file != NULL);

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Nabila TOMBSTONE\n") == 0);

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Nabila 90\n") == 0);

    assert(fgetc(file) == EOF);
    assert(!ferror(file));
    assert(fclose(file) == 0);

    /* Aucune nouvelle SSTable ne doit etre creee */
    assert(stat("data/sstables/sst_000003.sst", &info) == -1);
    assert(errno == ENOENT);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC11 - Cle dupliquee dans une SSTable : PASSED\n");
}

/* TC12 : Refuser une SSTable avec des cles mal ordonnees */
static void test_unsorted_sstable(void)
{
    /* Arrange */
    setup_test_env();

    LSMTree tree;
    struct stat info;

    assert(lsm_tree_init(&tree));

    /* Premiere SSTable valide */
    assert(lsm_tree_set(&tree, "Hajar", 10));
    assert(lsm_tree_flush(&tree));

    /* Deuxieme SSTable valide */
    assert(lsm_tree_set(&tree, "Zaynab", 10));
    assert(lsm_tree_flush(&tree));

    assert(count_sstables() == 2);

    /* Simuler une SSTable avec un ordre incorrect */
    FILE *file = fopen("data/sstables/sst_000002.sst", "w");

    assert(file != NULL);
    assert(fprintf(file, "Zaynab 10\nAli 20\n") > 0);
    assert(fclose(file) == 0);

    /* Act */
    int result = lsm_tree_compact(&tree);

    /* Assert : la compaction doit echouer */
    assert(result == 0);

    /* Les deux SSTables doivent rester presentes */
    assert(count_sstables() == 2);

    char line[256];

    /* Verifier le contenu de la premiere SSTable */
    file = fopen("data/sstables/sst_000001.sst", "r");

    assert(file != NULL);
    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Hajar 10\n") == 0);
    assert(fgetc(file) == EOF);
    assert(!ferror(file));
    assert(fclose(file) == 0);

    /* Verifier le contenu de la deuxieme SSTable */
    file = fopen("data/sstables/sst_000002.sst", "r");

    assert(file != NULL);

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Zaynab 10\n") == 0);

    assert(fgets(line, sizeof(line), file) != NULL);
    assert(strcmp(line, "Ali 20\n") == 0);

    assert(fgetc(file) == EOF);
    assert(!ferror(file));
    assert(fclose(file) == 0);

    /* Aucune nouvelle SSTable ne doit etre creee */
    assert(stat("data/sstables/sst_000003.sst", &info) == -1);
    assert(errno == ENOENT);

    /* Cleanup */
    lsm_tree_close(&tree);
    teardown_test_env();

    printf("TC12 - Ordre incorrect des cles : PASSED\n");
}


/* Execution des tests de compaction */
int main(void)
{
    printf("========================================\n");
    printf("       TESTS LSM TREE COMPACTION        \n");
    printf("========================================\n\n");

    test_empty();
    test_single();
    test_merge();
    test_duplicate_keys();
    test_tombstone();
    test_reinsertion();
    test_recovery();
    test_memtable_wal();
    test_corrupted_sstable();

    /* Nouveaux tests de validation des SSTables */
    test_empty_sstable();
    test_duplicate_key_in_sstable();
    test_unsorted_sstable();

    printf("\n========================================\n");
    printf("Tous les tests de compaction sont passes.\n");
    printf("12/12 tests PASSED\n");
    printf("========================================\n");

    return 0;
}