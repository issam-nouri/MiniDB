/* MiniDB : charge fonctionnelle, avec les seuils du moteur LSM.
   Chaque lancement cree un dossier neuf. Aucune donnee existante n'est effacee. */
#include "lsm_tree.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#define enter_dir(p) _chdir(p)
#else
#include <unistd.h>
#define make_dir(p) mkdir(p, 0700)
#define enter_dir(p) chdir(p)
#endif

#define TOTAL 10000
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "ECHEC ligne %d : %s\n", __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

static void setup(void)
{
    char dir[64];
    for (unsigned n = 0; ; n++) {
        snprintf(dir, sizeof(dir), "test_load_10000_%u", n);
        if (make_dir(dir) == 0)
            break;
        CHECK(errno == EEXIST);
    }
    CHECK(enter_dir(dir) == 0);
    CHECK(make_dir("data") == 0);
    CHECK(make_dir(LSM_SSTABLE_DIR) == 0);
    printf("Dossier : %s\n", dir);
}

static unsigned count_files(void)
{
    DIR *dir = opendir(LSM_SSTABLE_DIR);
    CHECK(dir != NULL);
    unsigned count = 0;
    for (;;) {
        errno = 0;
        struct dirent *item = readdir(dir);
        if (!item) {
            CHECK(errno == 0);
            break;
        }
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        CHECK(strlen(item->d_name) == 14);
        CHECK(strncmp(item->d_name, "sst_", 4) == 0);
        CHECK(strspn(item->d_name + 4, "0123456789") == 6);
        CHECK(strcmp(item->d_name + 10, ".sst") == 0);
        count++;
    }
    CHECK(closedir(dir) == 0);
    return count;
}

static void make_key(char *key, int id)
{
    snprintf(key, LSM_KEY_SIZE, "K%05d", id);
}

/* L'ordre du B-Tree correspond a K00001, ..., K10000.
   Une cle manquante, dupliquee ou incorrecte provoque un echec. */
static int check_pair(const char *key, int value, void *context)
{
    int *seen = context;
    int expected = *seen + 1;
    char wanted[LSM_KEY_SIZE];
    make_key(wanted, expected);
    if (expected > TOTAL || strcmp(wanted, key) || value != expected * 10) {
        fprintf(stderr, "Attendu %s=%d, obtenu %s=%d\n",
                wanted, expected * 10, key, value);
        return 0;
    }
    *seen = expected;
    return 1;
}

static void check_export(const LSMTree *tree)
{
    int seen = 0;
    CHECK(lsm_tree_foreach(tree, check_pair, &seen));
    CHECK(seen == TOTAL);
}

int main(void)
{
    setup();
    LSMTree tree;
    CHECK(lsm_tree_init(&tree));
    unsigned flushes = 0, merges = 0, files = 0;
    char key[LSM_KEY_SIZE];

    /* 7919 est premier avec 10000 : chaque cle est inseree une seule fois,
       dans un ordre different de celui attendu a la lecture. */
    for (int i = 0; i < TOTAL; i++) {
        int id = (i * 7919) % TOTAL + 1;
        make_key(key, id);
        CHECK(lsm_tree_set(&tree, key, id * 10));
        CHECK(tree.memtable.count == (size_t)((i + 1) % LSM_MEMTABLE_MAX_KEYS));
        if ((i + 1) % LSM_MEMTABLE_MAX_KEYS == 0) {
            unsigned actual = count_files();
            if (files + 1 >= LSM_COMPACTION_THRESHOLD) {
                CHECK(actual == 1);
                merges++;
            } else {
                CHECK(actual == files + 1);
            }
            files = actual;
            flushes++;
        }
    }
    printf("TC01 - %d insertions, %u flushs, %u compactions, %u SSTable(s) : PASSED\n",
           TOTAL, flushes, merges, files);
    check_export(&tree);
    puts("TC02 - Export complet avant fermeture : PASSED");
    lsm_tree_close(&tree);

    LSMTree reopened;
    CHECK(lsm_tree_init(&reopened));
    check_export(&reopened);
    puts("TC03 - Export complet apres reouverture : PASSED");

    /* GET sur les bornes et autour des seuils, en complement du parcours complet. */
    const int probes[] = {1, 99, 100, 101, 399, 400, 401, 5000, 9999, 10000};
    int value = 0;
    for (size_t j = 0; j < sizeof(probes) / sizeof(probes[0]); j++) {
        make_key(key, probes[j]);
        CHECK(lsm_tree_get(&reopened, key, &value) == 1);
        CHECK(value == probes[j] * 10);
    }
    CHECK(lsm_tree_get(&reopened, "K10001", &value) == 0);
    lsm_tree_close(&reopened);
    puts("TC04 - GET sur 10 cles et une cle absente : PASSED");
    return 0;
}