/* MiniDB - Recuperation apres interruption du processus avant le flush.
   Lancer sans argument. Chaque execution cree un dossier de test isole. */
#include "lsm_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#include <windows.h>
#define make_dir(path) _mkdir(path)
#define enter(path) _chdir(path)
#else
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#define make_dir(path) mkdir(path, 0700)
#define enter(path) chdir(path)
#endif

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "ECHEC ligne %d : %s\n", __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void check_no_sstable(void)
{
    DIR *dir = opendir(LSM_SSTABLE_DIR);
    CHECK(dir != NULL);
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            CHECK(errno == 0);
            break;
        }
        CHECK(!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."));
    }
    CHECK(closedir(dir) == 0);
}

/* Le processus enfant est le seul a ouvrir le moteur avant la panne. */
static void writer(const char *folder)
{
    CHECK(enter(folder) == 0);
    CHECK(make_dir("data") == 0);
    CHECK(make_dir(LSM_SSTABLE_DIR) == 0);

    LSMTree tree;
    CHECK(lsm_tree_init(&tree));
    CHECK(lsm_tree_set(&tree, "Hajar", 100));
    CHECK(lsm_tree_set(&tree, "Zaynab", 200));
    CHECK(lsm_tree_set(&tree, "Issam", 300));
    CHECK(lsm_tree_set(&tree, "Hajar", 900));
    CHECK(lsm_tree_delete(&tree, "Zaynab"));
    check_no_sstable();

    /* Arret immediat de cet enfant uniquement, sans flush ni close. */
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 42);
#else
    raise(SIGKILL);
#endif
    exit(EXIT_FAILURE); /* Atteint uniquement si l'arret a echoue. */
}

/* Comparer le journal avant et apres la relecture, en mode texte pour Windows. */
static void check_log(void)
{
    const char *expected[] = {
        "SET Hajar 100\n", "SET Zaynab 200\n", "SET Issam 300\n",
        "SET Hajar 900\n", "DELETE Zaynab\n"
    };
    FILE *file = fopen(LSM_WAL_PATH, "r");
    CHECK(file != NULL);
    char line[128];
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        CHECK(fgets(line, sizeof(line), file) != NULL);
        CHECK(strcmp(line, expected[i]) == 0);
    }
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
}

static void verify_recovery(void)
{
    LSMTree tree;
    int value = 0;
    CHECK(lsm_tree_init(&tree));
    CHECK(lsm_tree_get(&tree, "Issam", &value) == 1 && value == 300);
    CHECK(lsm_tree_get(&tree, "Hajar", &value) == 1 && value == 900);
    CHECK(lsm_tree_get(&tree, "Zaynab", &value) == 0);
    /* Distinguer une suppression rejouee d'une cle jamais chargee. */
    CHECK(btree_ram_get_status(&tree.memtable, "Zaynab", &value) == 2);
    check_log();
    check_no_sstable();
    lsm_tree_close(&tree);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--writer") == 0)
        writer(argv[2]);
    CHECK(argc == 1);
    char folder[64];
    for (unsigned id = 0; ; id++) {
        snprintf(folder, sizeof(folder), "test_recovery_%u", id);
        if (make_dir(folder) == 0)
            break;
        CHECK(errno == EEXIST);
    }
    printf("Dossier : %s\n", folder);
    fflush(stdout);
#ifdef _WIN32
    /* argv[0] peut contenir des espaces. L'enfant n'utilise pas son nom. */
    intptr_t status = _spawnl(_P_WAIT, argv[0], "recovery.exe",
                              "--writer", folder, (char *)NULL);
    CHECK(status == 42);
#else
    pid_t child = fork();
    CHECK(child >= 0);
    if (child == 0)
        writer(folder);
    int status;
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
#endif
    CHECK(enter(folder) == 0);
    check_no_sstable();
    check_log();
    puts("TC01 - Arret brutal avant flush, WAL intact : PASSED");
    verify_recovery();
    puts("TC02 - Recuperation SET, mise a jour et DELETE : PASSED");
    verify_recovery();
    puts("TC03 - Deuxieme ouverture sans duplication du WAL : PASSED");
    return 0;
}