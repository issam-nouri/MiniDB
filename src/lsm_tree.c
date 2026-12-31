#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "lsm_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <limits.h>

/* Compatibilite Windows et Linux */
#ifdef _WIN32
#include <direct.h>
#include <windows.h>

#define lsm_mkdir(path) _mkdir(path)
#define lsm_rmdir(path) _rmdir(path)

#else
#include <unistd.h>

#define lsm_mkdir(path) mkdir(path, 0700)
#define lsm_rmdir(path) rmdir(path)

#endif

/* Repertoire temporaire pendant la reinitialisation */
#define LSM_PENDING "data/lsm_clear.pending"

/* Types de chemins utilises en interne */
enum LsmPath
{
    PATH_BAD,
    PATH_MISSING,
    PATH_FILE,
    PATH_DIR
};

/* Verifier le type d'un chemin et refuser les liens */
static enum LsmPath lsm_path(const char *name)
{
#ifdef _WIN32

    DWORD flags = GetFileAttributesA(name);

    if (flags == INVALID_FILE_ATTRIBUTES)
        return GetLastError() == ERROR_FILE_NOT_FOUND
                   ? PATH_MISSING
                   : PATH_BAD;

    /* Refuser les liens et points de reanalyse */
    if (flags & FILE_ATTRIBUTE_REPARSE_POINT)
        return PATH_BAD;

    return (flags & FILE_ATTRIBUTE_DIRECTORY)
               ? PATH_DIR
               : PATH_FILE;

#else

    struct stat info;

    if (lstat(name, &info) != 0)
        return errno == ENOENT ? PATH_MISSING : PATH_BAD;

    if (S_ISDIR(info.st_mode))
        return PATH_DIR;

    return S_ISREG(info.st_mode) ? PATH_FILE : PATH_BAD;

#endif
}

/* Creer un repertoire uniquement s'il n'existe pas */
static int lsm_ensure_dir(const char *path)
{
    enum LsmPath kind = lsm_path(path);

    return kind == PATH_DIR ||
           (kind == PATH_MISSING && lsm_mkdir(path) == 0);
}

static int lsm_wal_recover(LSMTree *tree);
static int lsm_maybe_compact(LSMTree *tree);

/* Enregistrer une operation SET dans le WAL */
static int lsm_wal_append_set(const char *key, int value)
{
    FILE *file = fopen(LSM_WAL_PATH, "a");

    if (file == NULL)
    {
        perror("Erreur ouverture WAL");
        return 0;
    }

    int success = 1;

    if (fprintf(file, "SET %s %d\n", key, value) < 0)
        success = 0;

    if (fclose(file) == EOF)
        success = 0;

    return success;
}
/* enregistrer un delete dans le wal */
static int lsm_wal_append_delete(const char *key)
{
    FILE *file = fopen(LSM_WAL_PATH, "a");

    if (file == NULL)
    {
        perror("Erreur ouverture WAL");
        return 0;
    }

    int success = 1;

    if (fprintf(file, "DELETE %s\n", key) < 0)
        success = 0;

    if (fclose(file) == EOF)
        success = 0;

    return success;
}
/*
 * Appliquer un SET dans la MemTable B-Tree RAM.
 * write_wal = 1 : enregistrer dans le WAL
 * write_wal = 0 : recovery, ne pas reecrire le WAL
 */
static int lsm_apply_set(LSMTree *tree, const char *key, int value, int write_wal)
{
    if (tree == NULL || key == NULL)
        return 0;

    size_t key_length = strlen(key);

    if (key_length == 0 || key_length >= LSM_KEY_SIZE ||
        strpbrk(key, " \t\r\n\v\f") != NULL)
        return 0;

    /* Enregistrer l'operation dans le WAL */
    if (write_wal && !lsm_wal_append_set(key, value))
        return 0;

    /* Inserer ou mettre a jour dans le B-Tree RAM */
    return btree_ram_set(&tree->memtable, key, value);
}

/* supprimer une cle dans la memtable */
static int lsm_apply_delete(LSMTree *tree, const char *key, int write_wal)
{
    if (tree == NULL || key == NULL)
        return 0;

    if (key[0] == '\0' || strlen(key) >= LSM_KEY_SIZE ||
        strpbrk(key, " \t\r\n\v\f") != NULL)
        return 0;

    /* enregistrer dans le wal */
    if (write_wal && !lsm_wal_append_delete(key))
        return 0;

    /* ajouter le tombstone dans la memtable */
    return btree_ram_delete(&tree->memtable, key);
}

int lsm_tree_init(LSMTree *tree)
{
    if (tree == NULL)
        return 0;

    /* Bloquer le moteur pendant l'initialisation */
    tree->blocked = 1;

    /* Initialiser la MemTable B-Tree RAM */
    btree_ram_init(&tree->memtable);

    /* Verifier ou creer le repertoire principal */
    if (!lsm_ensure_dir("data"))
        return 0;

    /* Refuser une reinitialisation interrompue */
    if (lsm_path(LSM_PENDING) != PATH_MISSING)
        return 0;

    /* Verifier ou creer le repertoire des SSTables */
    if (!lsm_ensure_dir(LSM_SSTABLE_DIR))
        return 0;

    /* Recuperer les donnees du WAL */
    if (!lsm_wal_recover(tree))
    {
        lsm_tree_close(tree);
        return 0;
    }

    /* Autoriser les operations apres initialisation reussie */
    tree->blocked = 0;

    return 1;
}

/*
 * WAL Recovery : reconstruire la MemTable a partir des operations enregistrees.
 */
static int lsm_wal_recover(LSMTree *tree)
{
    FILE *file = fopen(LSM_WAL_PATH, "r");

    if (file == NULL)
    {
        /* Premier demarrage : aucun WAL n'existe */
        if (errno == ENOENT)
        {
            return 1;
        }

        perror("Erreur lecture WAL");
        return 0;
    }

    char line[256];
    char key[LSM_KEY_SIZE];
    char extra;
    char number[50];
    int success = 1;

    while (fgets(line, sizeof(line), file) != NULL)
    {
        /* Verifier que la ligne est complete */
        if (strchr(line, '\n') == NULL)
        {
            fprintf(stderr, "WAL : ligne incomplete\n");
            success = 0;
            break;
        }

        /* recuperer les operations set et delete */
        int ok = 0;

        if (strncmp(line, "SET ", 4) == 0)
{
    /* Lire la valeur sous forme de texte */
    if (sscanf(line + 4, "%49s%*[ \t]%49s %c",
               key, number, &extra) == 2)
    {
        char *end;

        /* Reinitialiser les erreurs de conversion */
        errno = 0;

        /* Convertir la valeur en entier long */
        long parsed = strtol(number, &end, 10);

        /* Verifier la validite et les limites de l'entier */
        if (errno == 0 &&
            end != number &&
            *end == '\0' &&
            parsed >= INT_MIN &&
            parsed <= INT_MAX)
        {
            ok = lsm_apply_set(tree, key, (int)parsed, 0);
        }
    }
}
        else if (strncmp(line, "DELETE ", 7) == 0)
{
    if (sscanf(line + 7, "%49s %c", key, &extra) == 1)
        ok = lsm_apply_delete(tree, key, 0);
}

        if (!ok)
        {
            fprintf(stderr, "WAL : operation invalide\n");
            success = 0;
            break;
        }
    }

    if (ferror(file))
    {
        success = 0;
    }

    if (fclose(file) == EOF)
    {
        success = 0;
    }

    return success;
}

int lsm_tree_set(LSMTree *tree, const char *key, int value)
{
    /* Refuser les operations si le moteur est bloque */
    if (tree == NULL || tree->blocked)
        return 0;

    if (!lsm_apply_set(tree, key, value, 1))
        return 0;

    /* Flush automatique si la MemTable est pleine */
    if (tree->memtable.count >= LSM_MEMTABLE_MAX_KEYS)
        return lsm_tree_flush(tree);

    return 1;
}
/* supprimer une cle et verifier la taille de la memtable */
int lsm_tree_delete(LSMTree *tree, const char *key)
{
    /* Refuser les operations si le moteur est bloque */
    if (tree == NULL || tree->blocked)
        return 0;

    if (!lsm_apply_delete(tree, key, 1))
        return 0;

    /* Flush automatique si la MemTable est pleine */
    if (tree->memtable.count >= LSM_MEMTABLE_MAX_KEYS)
        return lsm_tree_flush(tree);

    return 1;
}

/*
 * Rechercher une cle dans les SSTables.
 * Conserver la valeur de la SSTable ayant le plus grand ID.
 *
 * Hypothese temporaire : les IDs ne sont pas reutilises.
 * Retourne 1 si la cle existe, sinon 0.
 */
static int lsm_sstable_get(const char *key, int *value)
{
    DIR *dir = opendir(LSM_SSTABLE_DIR);

    if (dir == NULL)
    {
        if (errno != ENOENT)
            perror("Erreur ouverture dossier SSTables");
        return 0;
    }

    unsigned int newest_id = 0;
    int newest_value = 0;
    int newest_deleted = 0;
    int found = 0;
    int error = 0;
    struct dirent *entry;

    for (;;)
    {
        errno = 0;
        entry = readdir(dir);

        if (entry == NULL)
        {
            if (errno != 0)
            {
                perror("Erreur lecture dossier SSTables");
                error = 1;
            }
            break;
        }

        const char *name = entry->d_name;

        /* Accepter uniquement sst_XXXXXX.sst */
        if (strlen(name) != 14 ||
            strncmp(name, "sst_", 4) != 0 ||
            strcmp(name + 10, ".sst") != 0)
        {
            continue;
        }

        unsigned int id = 0;

        for (int i = 4; i < 10; i++)
        {
            if (name[i] < '0' || name[i] > '9')
            {
                id = 0;
                break;
            }

            id = id * 10u +
                 (unsigned int)(name[i] - '0');
        }

        /* Ignorer les SSTables plus anciennes */
        if (id == 0 || id <= newest_id)
            continue;

        char path[160];

        int n = snprintf(path, sizeof(path),
                         "%s/%s", LSM_SSTABLE_DIR, name);

        if (n < 0 || n >= (int)sizeof(path))
        {
            error = 1;
            break;
        }

        FILE *file = fopen(path, "r");

        if (file == NULL)
        {
            perror("Erreur ouverture SSTable");
            error = 1;
            break;
        }

        char line[256];
        char file_key[LSM_KEY_SIZE];
        char text_value[50];
        char extra;
        int file_error = 0;

        /* Parcourir les cles triees du fichier */
        while (fgets(line, sizeof(line), file) != NULL)
        {
            if (strchr(line, '\n') == NULL || sscanf(line, "%49s %49s %c", file_key, text_value, &extra) != 2)
            {
                file_error = 1;
                break;
            }

            int comparison = strcmp(file_key, key);

            if (comparison == 0)
            {
                if (strcmp(text_value, "TOMBSTONE") == 0)
                {
                    newest_deleted = 1;
                }
                else
                {
                    char *end;
                    errno = 0;
                    long number = strtol(text_value, &end, 10);

                    if (errno == ERANGE || *end != '\0' || number < INT_MIN || number > INT_MAX)
                    {
                        file_error = 1;
                        break;
                    }

                    newest_value = (int)number;
                    newest_deleted = 0;
                }

                newest_id = id;
                found = 1;
                break;
            }

            /* Le fichier est trie */
            if (comparison > 0)
                break;
        }

        if (ferror(file))
            file_error = 1;

        if (fclose(file) == EOF)
            file_error = 1;

        if (file_error)
        {
            fprintf(stderr,
                    "Erreur de lecture SSTable : %s\n", path);
            error = 1;
            break;
        }
    }

    if (closedir(dir) != 0)
        error = 1;

    if (error)
        return 0;

    if (found && !newest_deleted)
        *value = newest_value;

    return found && !newest_deleted;
}

/*
 * GET : chercher d'abord dans la MemTable B-Tree ram,
 * puis dans les SSTables si la cle est absente
 */
int lsm_tree_get(const LSMTree *tree, const char *key, int *value)
{
        /* Refuser la lecture si le moteur est bloque */
    if (tree == NULL || tree->blocked ||
        key == NULL || value == NULL)
        return 0;

    if (key[0] == '\0' || strlen(key) >= LSM_KEY_SIZE)
        return 0;

    /* chercher d'abord dans la memtable */
    int status = btree_ram_get_status(&tree->memtable, key, value);

    if (status == 1)
        return 1;

    if (status == 2)
        return 0;

    /* chercher sur disque si la cle est absente de la ram */
    return lsm_sstable_get(key, value);
}

/*
 * Fermer le moteur et liberer la memoire.
 */

void lsm_tree_close(LSMTree *tree)
{
    if (tree == NULL)
        return;

    btree_ram_free(&tree->memtable);
}

/* ecrire une cle dans la sstable */
static int lsm_write_entry(const char *key, int value, int deleted, void *context)
{
    FILE *file = context;

    if (deleted)
        return fprintf(file, "%s TOMBSTONE\n", key) >= 0;

    return fprintf(file, "%s %d\n", key, value) >= 0;
}
/* Calculer le prochain identifiant SSTable */
static unsigned int lsm_next_sstable_id(void)
{
    DIR *dir = opendir(LSM_SSTABLE_DIR);

    if (dir == NULL)
        return 0;

    unsigned int max_id = 0;

    /* Parcourir le dossier des SSTables */
    for (;;)
    {
        errno = 0;

        struct dirent *entry = readdir(dir);

        if (entry == NULL)
            break;

        const char *name = entry->d_name;

        /* Verifier le format sst_XXXXXX.sst */
        if (strlen(name) != 14 ||
            strncmp(name, "sst_", 4) != 0 ||
            strspn(name + 4, "0123456789") != 6 ||
            strcmp(name + 10, ".sst") != 0)
            continue;

        /* Extraire l'identifiant du fichier */
        unsigned int id =
            (unsigned int)strtoul(name + 4, NULL, 10);

        /* Conserver le plus grand identifiant */
        if (id > max_id)
            max_id = id;
    }

    int read_error = errno;

    /* Fermer le dossier et verifier les erreurs */
    if (closedir(dir) != 0 ||
        read_error != 0 ||
        max_id >= 999999)
        return 0;

    return max_id + 1;
}


/*
 * Ecrire la MemTable triee dans une nouvelle SSTable.
 * Cette premiere version conserve la MemTable et le WAL.
 * Retourne 1 si la SSTable est creee, sinon 0.
 */
int lsm_tree_write_sstable(const LSMTree *tree)
{
        /* Refuser l'ecriture si le moteur est bloque */
    if (tree == NULL || tree->blocked ||
        tree->memtable.count == 0)
    {
        return 0;
    }

    /* Calculer le prochain identifiant SSTable */
    unsigned int next_id = lsm_next_sstable_id();

    if (next_id == 0)
        return 0;

    /* Creer une nouvelle SSTable */
    for (unsigned int id = next_id; id <= 999999; ++id)
    {
        char final_path[160];
        char temp_path[160];

        int a = snprintf(final_path, sizeof(final_path),
                         "%s/sst_%06u.sst",
                         LSM_SSTABLE_DIR, id);

        int b = snprintf(temp_path, sizeof(temp_path),
                         "%s/sst_%06u.tmp",
                         LSM_SSTABLE_DIR, id);

        if (a < 0 || b < 0 ||
            a >= (int)sizeof(final_path) ||
            b >= (int)sizeof(temp_path))
        {
            return 0;
        }

        struct stat info;

        if (stat(final_path, &info) == 0)
        {
            continue;
        }

        if (errno != ENOENT)
        {
            perror("Erreur verification SSTable");
            return 0;
        }

        /* Creer un fichier temporaire sans ecraser
           un fichier existant */
        FILE *file = fopen(temp_path, "wx");

        if (file == NULL)
        {
            if (errno == EEXIST)
            {
                continue;
            }

            perror("Erreur creation SSTable");
            return 0;
        }

        int success = 1;
        /* Parcourir le B-Tree RAM dans l'ordre des cles */
        if (!btree_ram_foreach_raw(&tree->memtable, lsm_write_entry, file))
        {
            success = 0;
        }

        if (fclose(file) == EOF)
        {
            success = 0;
        }

        if (!success)
        {
            remove(temp_path);
            return 0;
        }

        /* Publier la SSTable seulement apres
           la fin de son ecriture */
        if (rename(temp_path, final_path) != 0)
        {
            perror("Erreur publication SSTable");
            remove(temp_path);
            return 0;
        }

        return 1;
    }

    return 0;
}

/* Ecrire la MemTable sur disque et vider le WAL */
int lsm_tree_flush(LSMTree *tree)
{
    if (tree == NULL || tree->memtable.count == 0)
        return 0;

    /* 1. Ecrire les donnees dans une SSTable */
    if (!lsm_tree_write_sstable(tree))
        return 0;

    /* 2. Vider le WAL apres la creation de la SSTable */
    FILE *wal = fopen(LSM_WAL_PATH, "w");

    if (wal == NULL)
    {
        perror("Erreur nettoyage WAL");
        return 0;
    }

    if (fclose(wal) == EOF)
    {
        perror("Erreur fermeture WAL");
        return 0;
    }

    /* 3. Liberer la MemTable */
    btree_ram_free(&tree->memtable);

    /* 4. Verifier la compaction automatique */
    if (!lsm_maybe_compact(tree))
    {
        fprintf(stderr,
                "Avertissement : echec compaction automatique\n");
    }

    return 1;
}

/* Recuperer les identifiants des SSTables */
static int lsm_collect_sstable_ids(unsigned int **ids,
                                   size_t *count)
{
    if (ids == NULL || count == NULL)
        return 0;

    *ids = NULL;
    *count = 0;

    DIR *dir = opendir(LSM_SSTABLE_DIR);

    if (dir == NULL)
        return 0;

    size_t capacity = 0;
    int success = 1;

    /* Parcourir les fichiers SSTables */
    for (;;)
    {
        errno = 0;
        struct dirent *entry = readdir(dir);

        if (entry == NULL)
        {
            if (errno != 0)
                success = 0;

            break;
        }

        const char *name = entry->d_name;

        /* Verifier le format du fichier */
        if (strlen(name) != 14 ||
            strncmp(name, "sst_", 4) != 0 ||
            strspn(name + 4, "0123456789") != 6 ||
            strcmp(name + 10, ".sst") != 0)
            continue;

        /* Extraire l'identifiant */
        unsigned int id =
            (unsigned int)strtoul(name + 4, NULL, 10);

        if (id == 0)
            continue;

                    /* Agrandir le tableau si necessaire */
        if (*count == capacity)
        {
            size_t new_capacity =
                (capacity == 0) ? 4 : capacity * 2;

            unsigned int *temp =
                realloc(*ids, new_capacity * sizeof(unsigned int));

            if (temp == NULL)
            {
                success = 0;
                break;
            }

            *ids = temp;
            capacity = new_capacity;
        }

        /* Ajouter l'identifiant au tableau */
        (*ids)[*count] = id;
        (*count)++;
    }

    if (closedir(dir) != 0)
        success = 0;

    /* Liberer la memoire en cas d'erreur */
    if (!success)
    {
        free(*ids);
        *ids = NULL;
        *count = 0;

        return 0;
    }

    return 1;
}
/* Comparer deux identifiants SSTables */
static int lsm_compare_ids(const void *a, const void *b)
{
    unsigned int id1 = *(const unsigned int *)a;
    unsigned int id2 = *(const unsigned int *)b;

    if (id1 < id2)
        return -1;

    if (id1 > id2)
        return 1;

    return 0;
}

/* Lire une SSTable et fusionner son contenu */
static int lsm_merge_sstable(LSMTree *merged, unsigned int id)
{
    if (merged == NULL || id == 0)
        return 0;

    /* Construire le chemin de la SSTable */
    char path[160];

    int n = snprintf(path, sizeof(path),
                     "%s/sst_%06u.sst",
                     LSM_SSTABLE_DIR, id);

    if (n < 0 || n >= (int)sizeof(path))
        return 0;

    /* Ouvrir la SSTable en lecture */
    FILE *file = fopen(path, "r");

    if (file == NULL)
    {
        perror("Erreur ouverture SSTable");
        return 0;
    }
        /* Variables de lecture */
    char line[256];
    char key[LSM_KEY_SIZE];
    char text_value[50];
    char extra;
    int success = 1;

        /* Variables de validation de la SSTable */
    char previous[LSM_KEY_SIZE];
    int has_key = 0;

    /* Lire la SSTable ligne par ligne */
    while (fgets(line, sizeof(line), file) != NULL)
    {
        /* Verifier le format de la ligne */
        if (strchr(line, '\n') == NULL ||
            sscanf(line, "%49s%*[ \t]%49s %c",
                   key, text_value, &extra) != 2)
        {
            fprintf(stderr, "Erreur format SSTable : %s\n", path);
            success = 0;
            break;
        }

                /* Verifier l'ordre strictement croissant des cles */
        if (has_key && strcmp(previous, key) >= 0)
        {
            fprintf(stderr, "Erreur ordre ou doublon SSTable : %s\n", path);
            success = 0;
            break;
        }

        /* Memoriser la cle actuelle pour la prochaine iteration */
        strcpy(previous, key);
        has_key = 1;

            /* Traiter les suppressions */
        if (strcmp(text_value, "TOMBSTONE") == 0)
        {
            if (!btree_ram_delete(&merged->memtable, key))
            {
                success = 0;
                break;
            }
        }
        else
        {
            /* Convertir la valeur en entier */
            char *end;
            errno = 0;

            long value = strtol(text_value, &end, 10);

            /* Verifier la conversion */
            if (errno == ERANGE ||
                end == text_value ||
                *end != '\0' ||
                value < INT_MIN ||
                value > INT_MAX)
            {
                success = 0;
                break;
            }

            /* Inserer ou mettre a jour la valeur */
            if (!btree_ram_set(&merged->memtable,
                               key, (int)value))
            {
                success = 0;
                break;
            }
        }
    }
        /* Refuser une SSTable vide */
    if (!has_key)
    {
        fprintf(stderr, "Erreur SSTable vide : %s\n", path);
        success = 0;
    }
        /* Verifier les erreurs de lecture */
    if (ferror(file))
    {
        fprintf(stderr, "Erreur lecture SSTable : %s\n", path);
        success = 0;
    }

    /* Fermer le fichier */
    if (fclose(file) == EOF)
    {
        perror("Erreur fermeture SSTable");
        success = 0;
    }

    return success;
}

/* Compaction manuelle des SSTables */
int lsm_tree_compact(LSMTree *tree)
{
        /* Refuser la compaction si le moteur est bloque */
    if (tree == NULL || tree->blocked)
        return 0;

    unsigned int *ids = NULL;
    size_t count = 0;

    /* Recuperer les identifiants des SSTables */
    if (!lsm_collect_sstable_ids(&ids, &count))
        return 0;

    /* Aucune compaction necessaire */
    if (count < 2)
    {
        free(ids);
        return 1;
    }

    /* Trier les identifiants par ordre croissant */
    qsort(ids, count, sizeof(unsigned int), lsm_compare_ids);

    /* Creer un LSM temporaire pour la fusion */
    LSMTree merged = {0};

    /* Initialiser le B-Tree RAM temporaire */
    btree_ram_init(&merged.memtable);

    /* Fusionner les SSTables de la plus ancienne
       a la plus recente */
    int success = 1;

    for (size_t i = 0; i < count; i++)
    {
        if (!lsm_merge_sstable(&merged, ids[i]))
        {
            fprintf(stderr,
                    "Erreur fusion SSTable %u\n", ids[i]);

            success = 0;
            break;
        }
    }

       /* Ecrire la SSTable fusionnee sur disque */
    if (success)
    {
        if (!lsm_tree_write_sstable(&merged))
        {
            fprintf(stderr,
                    "Erreur ecriture SSTable fusionnee\n");

            success = 0;
        }
    }

      /* Supprimer les anciennes SSTables
       uniquement apres une fusion reussie */
    if (success)
    {
        for (size_t i = 0; i < count; i++)
        {
            char path[160];

            /* Construire le chemin de l'ancienne SSTable */
            int n = snprintf(path, sizeof(path),
                             "%s/sst_%06u.sst",
                             LSM_SSTABLE_DIR, ids[i]);

            if (n < 0 || n >= (int)sizeof(path))
            {
                success = 0;
                break;
            }

            /* Supprimer l'ancien fichier */
            if (remove(path) != 0)
            {
                perror("Erreur suppression SSTable");
                success = 0;
                break;
            }
        }
    }

    /* Liberer le B-Tree temporaire */
    btree_ram_free(&merged.memtable);

    free(ids);
    return success;
}

/* Verifier si une compaction automatique est necessaire */
static int lsm_maybe_compact(LSMTree *tree)
{
    if (tree == NULL)
        return 0;

    unsigned int *ids = NULL;
    size_t count = 0;

    /* Recuperer le nombre de SSTables */
    if (!lsm_collect_sstable_ids(&ids, &count))
        return 0;

    free(ids);

    /* Verifier le seuil de compaction */
    if (count >= LSM_COMPACTION_THRESHOLD)
    {
        return lsm_tree_compact(tree);
    }

    return 1;

}

    /* =========================================================
   Parcours des donnees visibles pour les snapshots
   ========================================================= */

/* Copier les entrees de la MemTable dans l'arbre temporaire */
static int lsm_copy_memtable_entry(
    const char *key,
    int value,
    int deleted,
    void *context)
{
    BTreeRam *merged = context;

    if (merged == NULL || key == NULL)
        return 0;

    /* Conserver les suppressions */
    if (deleted)
        return btree_ram_delete(merged, key);

    /* Inserer ou mettre a jour la valeur */
    return btree_ram_set(merged, key, value);
}

/* Parcourir uniquement les donnees visibles du LSM-tree */
int lsm_tree_foreach(
    const LSMTree *tree,
    int (*visit)(const char *key, int value, void *context),
    void *context)
{
        /* Refuser l'export si le moteur est bloque */
    if (tree == NULL || tree->blocked || visit == NULL)
        return 0;

    unsigned int *ids = NULL;
    size_t count = 0;

    /* Recuperer les identifiants des SSTables */
    if (!lsm_collect_sstable_ids(&ids, &count))
        return 0;

    /* Trier les SSTables de la plus ancienne a la plus recente */
    if (count > 1)
        qsort(ids, count, sizeof(*ids), lsm_compare_ids);

    /* Initialiser un arbre temporaire */
    LSMTree merged = {0};
    btree_ram_init(&merged.memtable);

    int success = 0;

    /* Fusionner les donnees presentes sur disque */
    for (size_t i = 0; i < count; i++)
    {
        if (!lsm_merge_sstable(&merged, ids[i]))
            goto cleanup;
    }

    /* Appliquer les modifications les plus recentes */
    if (!btree_ram_foreach_raw(
            &tree->memtable,
            lsm_copy_memtable_entry,
            &merged.memtable))
        goto cleanup;

    /* Exporter uniquement les entrees visibles */
    success = btree_ram_foreach(
        &merged.memtable,
        visit,
        context);

cleanup:

    /* Liberer les ressources temporaires */
    btree_ram_free(&merged.memtable);
    free(ids);

    return success;
}

/* Deplacer une SSTable ou la restaurer en cas d'echec */
static int lsm_move_sst(unsigned int id, int undo)
{
    char src[160];
    char dst[160];

    /* Construire le chemin original */
    int a = snprintf(
        src,
        sizeof(src),
        LSM_SSTABLE_DIR "/sst_%06u.sst",
        id
    );

    /* Construire le chemin temporaire */
    int b = snprintf(
        dst,
        sizeof(dst),
        LSM_PENDING "/sst_%06u.sst",
        id
    );

    /* Verifier la taille des chemins */
    if (a < 0 || (size_t)a >= sizeof(src) ||
        b < 0 || (size_t)b >= sizeof(dst))
        return 0;

    /* Inverser les chemins en cas de restauration */
    const char *from = undo ? dst : src;
    const char *to = undo ? src : dst;

    /* Verifier les fichiers avant le deplacement */
    return lsm_path(from) == PATH_FILE &&
           lsm_path(to) == PATH_MISSING &&
           rename(from, to) == 0;
}


/* Injection de fautes uniquement pendant les tests */
#ifdef LSM_TEST_ROLLBACK

int lsm_test_rename(const char *from, const char *to);

#define CLEAR_RENAME lsm_test_rename

#else

#define CLEAR_RENAME rename

#endif

/*
 * Reinitialiser le moteur LSM-tree.
 * Cette fonction necessite un acces exclusif au moteur.
 */
int lsm_tree_clear(LSMTree *tree)
{
        /* Verifier les arguments et l'etat du moteur */
    if (tree == NULL || tree->blocked)
        return 0;

    /* Verifier les repertoires */
    if (lsm_path("data") != PATH_DIR ||
        lsm_path(LSM_SSTABLE_DIR) != PATH_DIR)
        return 0;

    /* Detecter une reinitialisation interrompue */
    if (lsm_path(LSM_PENDING) != PATH_MISSING)
    {
        tree->blocked = 1;
        return 0;
    }

    /* Verifier le fichier WAL */
    enum LsmPath wal = lsm_path(LSM_WAL_PATH);

    if (wal != PATH_FILE && wal != PATH_MISSING)
        return 0;

    /* Recuperer les identifiants des SSTables */
    unsigned int *ids = NULL;
    size_t count = 0;
    size_t moved = 0;

    if (!lsm_collect_sstable_ids(&ids, &count))
        return 0;

    int success = 0;
    int wal_moved = 0;
    int rollback_failed = 0;

    char backup[96];

    /* Aucun fichier a sauvegarder */
    if (count == 0 && wal == PATH_MISSING)
        goto reset_memory;

    /* Trouver un nom de sauvegarde disponible */
    for (unsigned int n = 0; ; n++)
    {
        snprintf(
            backup,
            sizeof(backup),
            "data/lsm_backup_%06u",
            n
        );

        enum LsmPath kind = lsm_path(backup);

        if (kind == PATH_MISSING)
            break;

        if (kind == PATH_BAD || n == 999999)
            goto cleanup;
    }

    /* Creer le repertoire temporaire */
    if (lsm_mkdir(LSM_PENDING) != 0)
        goto cleanup;

    /* Sauvegarder le WAL */
    if (wal == PATH_FILE)
    {
        if (rename(
                LSM_WAL_PATH,
                LSM_PENDING "/lsm.wal"
            ) != 0)
            goto rollback;

        wal_moved = 1;
    }

    /* Sauvegarder toutes les SSTables */
    while (moved < count)
    {
        if (!lsm_move_sst(ids[moved], 0))
            goto rollback;

        moved++;
    }

        /* Finaliser la sauvegarde */
    if (CLEAR_RENAME(LSM_PENDING, backup) != 0)
        goto rollback;

reset_memory:

    /* Liberer et reinitialiser la MemTable */
    btree_ram_free(&tree->memtable);

    success = 1;
    goto cleanup;

rollback:

    /* Restaurer les SSTables deja deplacees */
    while (moved > 0)
    {
        moved--;

        if (!lsm_move_sst(ids[moved], 1))
        {
            rollback_failed = 1;

            fprintf(
                stderr,
                "LSM : restauration manuelle requise pour %u\n",
                ids[moved]
            );
        }
    }

    /* Restaurer le WAL */
        if (wal_moved &&
        (lsm_path(LSM_WAL_PATH) != PATH_MISSING ||
         CLEAR_RENAME(LSM_PENDING "/lsm.wal", LSM_WAL_PATH) != 0))
    {
        rollback_failed = 1;

        fprintf(
            stderr,
            "LSM : restauration manuelle du WAL requise\n"
        );
    }

    /* Supprimer le dossier temporaire si le rollback a reussi */
    if (!rollback_failed)
    {
        if (lsm_rmdir(LSM_PENDING) != 0)
        {
            rollback_failed = 1;

            fprintf(
                stderr,
                "LSM : impossible de supprimer le dossier pending\n"
            );
        }
    }

    /* Bloquer le moteur si la restauration est incomplete */
    if (rollback_failed)
    {
        tree->blocked = 1;

        fprintf(
            stderr,
            "LSM : moteur bloque apres echec du rollback. "
            "Restauration manuelle necessaire.\n"
        );
    }

cleanup:

    /* Liberer les ressources temporaires */
    free(ids);

    return success;
}