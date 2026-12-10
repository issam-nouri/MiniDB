
#include "storage_btree.h"
#include "btree_disk.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

#define LOG_FILE   "data/data.log"
#define INDEX_FILE "data/index.btree"
#define TEMP_INDEX "data/index.btree.tmp"

/*
 * Creer un index persistant a partir du log existant.
 * L'index temporaire est renomme apres construction.
 */
static int create_index_from_log(void)
{
    FILE *file = fopen(TEMP_INDEX, "wb");

    if (file == NULL)
        return 0;

    unsigned char empty_page[BTREE_PAGE_SIZE] = {0};

    size_t written = fwrite(
        empty_page, 1, sizeof(empty_page), file
    );

    int close_ok = fclose(file) == 0;

    if (written != sizeof(empty_page) || !close_ok)
    {
        remove(TEMP_INDEX);
        return 0;
    }

    // Initialiser la page 0 de l'index
    BTreeHeader header = {
        .root_page = INVALID_PAGE,
        .page_count = 1
    };

    if (!btree_disk_write_header(TEMP_INDEX, &header))
    {
        remove(TEMP_INDEX);
        return 0;
    }

    FILE *log = fopen(LOG_FILE, "rb");

    if (log == NULL)
    {
        remove(TEMP_INDEX);
        return 0;
    }

    int ok = 1;
    char line[256];

    while (1)
    {
        // Position du prochain enregistrement
        long position = ftell(log);

        if (position < 0)
        {
            ok = 0;
            break;
        }

        if (fgets(line, sizeof(line), log) == NULL)
        {
            if (ferror(log))
                ok = 0;
            break;
        }

        char key[KEY_SIZE];
        int value;
        char extra;

        // Format attendu : Alice 90
        if (sscanf(line, "%49s %d %c",
                   key, &value, &extra) != 2)
        {
            ok = 0;
            break;
        }

        // Une cle repetee recevra le dernier offset
        if (!btree_disk_insert(
                TEMP_INDEX, key, (int64_t)position))
        {
            ok = 0;
            break;
        }
    }

    if (fclose(log) != 0)
        ok = 0;

    if (!ok || rename(TEMP_INDEX, INDEX_FILE) != 0)
    {
        remove(TEMP_INDEX);
        return 0;
    }

    return 1;
}

/* Initialisation du stockage B-Tree */
int storage_btree_init(void)
{
    // S'assurer que data.log existe
    FILE *log = fopen(LOG_FILE, "ab");

    if (log == NULL)
        return 0;

    if (fclose(log) != 0)
        return 0;

    // Verifier si l'index existe deja
    FILE *index = fopen(INDEX_FILE, "rb");

    if (index != NULL)
    {
        int close_ok = fclose(index) == 0;
        BTreeHeader header;

        return close_ok &&
            btree_disk_read_header(INDEX_FILE, &header);
    }

    if (errno != ENOENT)
        return 0;

    // Premier demarrage : importer les donnees
    return create_index_from_log();
}

/* SET : ecrire dans le log, puis indexer */
int storage_btree_set(const char *key, int value)
{
    if (key == NULL || key[0] == '\0' ||
        strlen(key) >= KEY_SIZE ||
        strpbrk(key, " \t\r\n") != NULL)
        return 0;

    FILE *log = fopen(LOG_FILE, "ab");

    if (log == NULL)
        return 0;

    // Trouver l'offset de la nouvelle ligne
    if (fseek(log, 0, SEEK_END) != 0)
    {
        fclose(log);
        return 0;
    }

    long position = ftell(log);

    if (position < 0)
    {
        fclose(log);
        return 0;
    }

    // Ecrire la valeur dans data.log
    int write_ok =
        fprintf(log, "%s %d\n", key, value) >= 0;

    int close_ok = fclose(log) == 0;

    if (!write_ok || !close_ok)
        return 0;

    // Inserer ou actualiser la cle dans l'index
    return btree_disk_insert(
        INDEX_FILE, key, (int64_t)position
    );
}

/* GET : retrouver l'offset et lire la valeur */
int storage_btree_get(const char *key, int *value)
{
    if (key == NULL || value == NULL)
        return 0;

    int64_t offset;

    // 1. Recherche dans index.btree
    if (!btree_disk_find_offset(
            INDEX_FILE, key, &offset))
        return 0;

    if (offset < 0 || offset > LONG_MAX)
        return 0;

    // 2. Lecture de data.log
    FILE *log = fopen(LOG_FILE, "rb");

    if (log == NULL)
        return 0;

    if (fseek(log, (long)offset, SEEK_SET) != 0)
    {
        fclose(log);
        return 0;
    }

    char stored_key[KEY_SIZE];
    int stored_value;

    int read_ok = fscanf(
        log, "%49s %d", stored_key, &stored_value
    ) == 2;

    int close_ok = fclose(log) == 0;

    // 3. Verifier et retourner la valeur
    if (!read_ok || !close_ok ||
        strcmp(key, stored_key) != 0)
        return 0;

    *value = stored_value;
    return 1;
}

void storage_btree_close(void)
{
    // Aucun fichier ne reste ouvert.
    // L'index est deja persistant sur disque.
}
