/* Tests exclusivement dans un nouveau repertoire temporaire. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "lsm_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <errno.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define MD(p) _mkdir(p)
#define CD(p) _chdir(p)
#define RD(p) _rmdir(p)
#else
#include <unistd.h>
#define MD(p) mkdir(p, 0700)
#define CD(p) chdir(p)
#define RD(p) rmdir(p)
#endif

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "ECHEC ligne %d : %s\n", __LINE__, #x); exit(1); \
} } while (0)

static void isolate(void)
{
#ifdef _WIN32
    char tmp[MAX_PATH + 1], path[MAX_PATH + 1];
    DWORD length = GetTempPathA(MAX_PATH, tmp);
    CHECK(length > 0 && length < MAX_PATH);
    for (unsigned i = 0; ; i++) {
        int n = snprintf(path, sizeof(path), "%sMiniDB_clear_%lu_%u",
                         tmp, (unsigned long)GetCurrentProcessId(), i);
        CHECK(n > 0 && (size_t)n < sizeof(path));
        if (MD(path) == 0) break;
        CHECK(errno == EEXIST);
    }
#else
    char path[] = "/tmp/MiniDB_clear_XXXXXX";
    CHECK(mkdtemp(path) != NULL);
#endif
    CHECK(CD(path) == 0);
    printf("Test isole : %s\n", path);
}

static int exists(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0) return 1;
    CHECK(errno == ENOENT);
    return 0;
}

static void write_text(const char *path, const char *s)
{
    FILE *f = fopen(path, "w");
    CHECK(f && fputs(s, f) >= 0);
    CHECK(fclose(f) == 0);
}

static void same_text(const char *path, const char *s)
{
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    while (*s) CHECK(fgetc(f) == (unsigned char)*s++);
    CHECK(fgetc(f) == EOF && !ferror(f));
    CHECK(fclose(f) == 0);
}

static int count_entry(const char *key, int value, void *context)
{
    (void)key;
    (void)value;
    ++*(int *)context;
    return 1;
}

static void empty(LSMTree *t)
{
    int seen = 0, value = 0;
    CHECK(t->memtable.count == 0);
    CHECK(lsm_tree_foreach(t, count_entry, &seen) == 1 && seen == 0);
    CHECK(lsm_tree_get(t, "Hajar", &value) == 0);
    CHECK(lsm_tree_get(t, "Zaynab", &value) == 0);
    CHECK(lsm_tree_get(t, "Issam", &value) == 0);
}

int main(void)
{
    isolate();
    LSMTree t;
    int v = 0, seen = 0;
    CHECK(lsm_tree_init(NULL) == 0 && lsm_tree_clear(NULL) == 0);
    CHECK(lsm_tree_init(&t) == 1);
    CHECK(lsm_tree_clear(&t) == 1 && lsm_tree_clear(&t) == 1);
    CHECK(lsm_tree_flush(&t) == 0 && lsm_tree_compact(&t) == 1);
    empty(&t);
    puts("TC01 - Arguments, base vide et idempotence : PASSED");

    write_text("data/replication.log", "temoin\n");
    write_text("data/sstables/notes.txt", "note\n");
    CHECK(lsm_tree_set(&t, "Hajar", 10));
    CHECK(lsm_tree_flush(&t));
    CHECK(lsm_tree_set(&t, "Zaynab", 20));
    CHECK(lsm_tree_flush(&t));
    CHECK(lsm_tree_delete(&t, "Hajar"));
    CHECK(lsm_tree_set(&t, "Issam", 30));
    CHECK(lsm_tree_clear(&t) == 1);
    empty(&t);
    CHECK(!exists(LSM_WAL_PATH));
    CHECK(!exists("data/sstables/sst_000001.sst"));
    CHECK(!exists("data/sstables/sst_000002.sst"));
    same_text("data/lsm_backup_000000/sst_000001.sst", "Hajar 10\n");
    same_text("data/lsm_backup_000000/sst_000002.sst", "Zaynab 20\n");
    same_text("data/lsm_backup_000000/lsm.wal", "DELETE Hajar\nSET Issam 30\n");
    same_text("data/replication.log", "temoin\n");
    same_text("data/sstables/notes.txt", "note\n");
    puts("TC02 - RAM, WAL, SSTables, sauvegarde et fichiers tiers : PASSED");

    lsm_tree_close(&t);
    CHECK(lsm_tree_init(&t));
    empty(&t);
    CHECK(lsm_tree_set(&t, "Nouvelle", -123));
    lsm_tree_close(&t);
    CHECK(lsm_tree_init(&t));
    CHECK(lsm_tree_get(&t, "Nouvelle", &v) && v == -123);
    CHECK(lsm_tree_foreach(&t, count_entry, &seen) && seen == 1);
    CHECK(lsm_tree_clear(&t));
    same_text("data/lsm_backup_000001/lsm.wal", "SET Nouvelle -123\n");
    same_text("data/lsm_backup_000000/sst_000001.sst", "Hajar 10\n");
    puts("TC03 - Reouverture, rechargement et seconde sauvegarde : PASSED");

    CHECK(lsm_tree_set(&t, "Hajar", 7));
    CHECK(MD("data/sstables/sst_000007.sst") == 0);
    CHECK(lsm_tree_clear(&t) == 0);
    same_text(LSM_WAL_PATH, "SET Hajar 7\n");
    CHECK(lsm_tree_get(&t, "Hajar", &v) && v == 7);
    CHECK(!exists("data/lsm_clear.pending"));
    CHECK(RD("data/sstables/sst_000007.sst") == 0);
    lsm_tree_close(&t);
    CHECK(MD("data/lsm_clear.pending") == 0);
    CHECK(lsm_tree_init(&t) == 0);
    CHECK(RD("data/lsm_clear.pending") == 0);
    CHECK(lsm_tree_init(&t));
    CHECK(lsm_tree_get(&t, "Hajar", &v) && v == 7);
    CHECK(lsm_tree_clear(&t));
    lsm_tree_close(&t);
    puts("TC04 - Echec, retour arriere et interruption detectee : PASSED");

        /* TC05 : Detection des WAL corrompus */

    const char *bad[] = {
        "SET Hajar 10",
        "SET Zaynab 12abc\n",
        "SET Hajar 10 20\n",
        "DELETE Hajar Zaynab\n",
        "SET Hajar 10\nSET Zaynab ABC\n",
        "SET Max 2147483648\n",
        "SET Min -2147483649\n",
        "SET Max 999999999999999999999999\n"
    };

    /* Tester chaque WAL invalide */
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
    {
        /* Simuler une corruption du WAL */
        write_text(LSM_WAL_PATH, bad[i]);

        /* Le moteur doit refuser le demarrage */
        CHECK(lsm_tree_init(&t) == 0);

        /* Le WAL original doit rester intact */
        same_text(LSM_WAL_PATH, bad[i]);
    }

    puts("TC05 - WAL invalide refuse et conserve : PASSED");

        /* TC06 : Verification des limites numeriques */

    /* Reinitialiser le WAL de test */
    write_text(LSM_WAL_PATH, "");

    CHECK(lsm_tree_init(&t) == 1);

    /* Refuser les caracteres interdits */
    CHECK(lsm_tree_set(&t, "A\vB", 1) == 0);
    CHECK(lsm_tree_delete(&t, "A\fB") == 0);

    /* Verifier que le WAL reste vide */
    same_text(LSM_WAL_PATH, "");

    /* Inserer les valeurs limites autorisees */
    CHECK(lsm_tree_set(&t, "Hajar", INT_MIN) == 1);
    CHECK(lsm_tree_set(&t, "Zaynab", INT_MAX) == 1);

    /* Fermer le moteur */
    lsm_tree_close(&t);

    /* Simuler un redemarrage */
    CHECK(lsm_tree_init(&t) == 1);

    /* Verifier la recuperation des valeurs limites */
    CHECK(lsm_tree_get(&t, "Hajar", &v) == 1 && v == INT_MIN);

    CHECK(lsm_tree_get(&t, "Zaynab", &v) == 1 && v == INT_MAX);

    /* Liberation des ressources */
    lsm_tree_close(&t);

    puts("TC06 - Cles invalides et bornes INT_MIN/INT_MAX : PASSED");

    puts("6/6 tests PASSED");

    return 0;
}