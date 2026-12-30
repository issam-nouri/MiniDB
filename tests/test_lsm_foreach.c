/* Tests du parcours LSM. Chaque cas travaille dans un dossier neuf. */
#include "lsm_tree.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef NDEBUG
#error "Ces tests exigent des assertions actives."
#endif

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#define change_dir(p) _chdir(p)
#else
#include <unistd.h>
#define make_dir(p) mkdir(p, 0700)
#define change_dir(p) chdir(p)
#endif

typedef struct {
    const char *key;
    int value;
} Entry;

typedef struct {
    const Entry *expected;
    size_t count;
    size_t seen;
} Check;

/* Le B-Tree visite les cles par ordre croissant. Comparer chaque paire
   detecte aussi les doublons, les cles manquantes et les tombstones exportes. */
static int check_entry(const char *key, int value, void *context)
{
    Check *check = context;
    assert(check->seen < check->count);
    const Entry *entry = &check->expected[check->seen];
    assert(strcmp(key, entry->key) == 0);
    assert(value == entry->value);
    check->seen++;
    return 1;
}

static void expect_entries(const LSMTree *tree, const Entry *expected, size_t count)
{
    Check check = {expected, count, 0};
    assert(lsm_tree_foreach(tree, check_entry, &check) == 1);
    assert(check.seen == count);
}

static void test_empty(LSMTree *tree)
{
    expect_entries(tree, NULL, 0);
}

static void test_memtable(LSMTree *tree)
{
    assert(lsm_tree_set(tree, "Zaynab", 20));
    assert(lsm_tree_set(tree, "Hajar", 10));
    const Entry expected[] = {{"Hajar", 10}, {"Zaynab", 20}};
    expect_entries(tree, expected, 2);
}

static void test_disk_versions(LSMTree *tree)
{
    assert(lsm_tree_set(tree, "Hajar", 100));
    assert(lsm_tree_set(tree, "Issam", 200));
    assert(lsm_tree_flush(tree));
    assert(lsm_tree_set(tree, "Hajar", 500));
    assert(lsm_tree_flush(tree));
    const Entry expected[] = {{"Hajar", 500}, {"Issam", 200}};
    expect_entries(tree, expected, 2);
}

static void test_mixed(LSMTree *tree)
{
    assert(lsm_tree_set(tree, "Hajar", 100));
    assert(lsm_tree_set(tree, "Zaynab", 200));
    assert(lsm_tree_set(tree, "Issam", 300));
    assert(lsm_tree_flush(tree));
    assert(lsm_tree_set(tree, "Hajar", 900));
    assert(lsm_tree_delete(tree, "Zaynab"));
    assert(lsm_tree_set(tree, "Noha", 400));
    const Entry expected[] = {{"Hajar", 900}, {"Issam", 300}, {"Noha", 400}};
    expect_entries(tree, expected, 3);
}

static void test_disk_delete(LSMTree *tree)
{
    assert(lsm_tree_set(tree, "Zaynab", 10));
    assert(lsm_tree_flush(tree));
    assert(lsm_tree_delete(tree, "Zaynab"));
    assert(lsm_tree_flush(tree));
    expect_entries(tree, NULL, 0);
}

static void test_reinsert(LSMTree *tree)
{
    test_disk_delete(tree);
    assert(lsm_tree_set(tree, "Zaynab", 42));
    const Entry expected[] = {{"Zaynab", 42}};
    expect_entries(tree, expected, 1);
}

static int stop_visit(const char *key, int value, void *context)
{
    (void)key;
    (void)value;
    int *calls = context;
    (*calls)++;
    return 0;
}

static void test_stop(LSMTree *tree)
{
    int calls = 0;
    assert(lsm_tree_set(tree, "Ali", 1));
    assert(lsm_tree_set(tree, "Zaynab", 2));
    assert(lsm_tree_foreach(tree, stop_visit, &calls) == 0);
    assert(calls == 1);
    const Entry expected[] = {{"Ali", 1}, {"Zaynab", 2}};
    expect_entries(tree, expected, 2);
}

static int allow_null(const char *key, int value, void *context)
{
    assert(context == NULL);
    assert(strcmp(key, "Ali") == 0 && value == 1);
    return 1;
}

static void test_arguments(LSMTree *tree)
{
    assert(lsm_tree_foreach(NULL, allow_null, NULL) == 0);
    assert(lsm_tree_foreach(tree, NULL, NULL) == 0);
    assert(lsm_tree_set(tree, "Ali", 1));
    assert(lsm_tree_foreach(tree, allow_null, NULL) == 1);
}

static void test_invalid_file(LSMTree *tree)
{
    assert(lsm_tree_set(tree, "Ali", 1));
    assert(lsm_tree_flush(tree));
    FILE *file = fopen(LSM_SSTABLE_DIR "/sst_000002.sst", "w");
    assert(file != NULL);
    assert(fclose(file) == 0);
    int calls = 0;
    assert(lsm_tree_foreach(tree, stop_visit, &calls) == 0);
    assert(calls == 0);
}

/* Un seul dossier par execution, un sous-dossier par cas.
   Ne jamais utiliser les donnees du projet pour simuler une corruption. */
static void setup_suite(void)
{
    char path[64];
    for (unsigned int i = 0; ; i++) {
        snprintf(path, sizeof(path), "test_foreach_%u", i);
        if (make_dir(path) == 0)
            break;
        if (errno != EEXIST) {
            perror(path);
            exit(EXIT_FAILURE);
        }
    }
    assert(change_dir(path) == 0);
}

int main(void)
{
    const struct {
        const char *name;
        void (*run)(LSMTree *);
    } tests[] = {
        {"Base vide", test_empty},
        {"MemTable seule", test_memtable},
        {"Derniere version sur disque sans doublon", test_disk_versions},
        {"MemTable prioritaire et suppression", test_mixed},
        {"Suppression sur disque", test_disk_delete},
        {"Reinsertion apres suppression", test_reinsert},
        {"Arret du callback et nouvel export", test_stop},
        {"Arguments et contexte NULL", test_arguments},
        {"SSTable vide sans export partiel", test_invalid_file}
    };
    const size_t total = sizeof(tests) / sizeof(tests[0]);
    setup_suite();
    size_t passed = 0;
    for (size_t i = 0; i < total; i++) {
        char dir[32];
        snprintf(dir, sizeof(dir), "TC%02u", (unsigned)(i + 1));
        assert(make_dir(dir) == 0);
        assert(change_dir(dir) == 0);
        assert(make_dir("data") == 0);
        assert(make_dir(LSM_SSTABLE_DIR) == 0);
        LSMTree tree;
        assert(lsm_tree_init(&tree));
        tests[i].run(&tree);
        lsm_tree_close(&tree);
        assert(change_dir("..") == 0);
        printf("%s - %s : PASSED\n", dir, tests[i].name);
        passed++;
    }
    assert(change_dir("..") == 0);
    printf("%u/%u tests PASSED\n", (unsigned)passed, (unsigned)total);
    return 0;
}
