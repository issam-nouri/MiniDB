
#include <stdio.h>
#include <stdint.h>

#include "btree_disk.h"

#define TEST_FILE "data/split_test.btree"

int main(void)
{
    // 1. Creer le fichier avec une page 0 vide
    FILE *file = fopen(TEST_FILE, "wb");

    if (file == NULL)
        return 1;

    unsigned char empty[BTREE_PAGE_SIZE] = {0};

    if (fwrite(empty, 1, sizeof(empty), file)
        != sizeof(empty))
    {
        fclose(file);
        return 1;
    }

    if (fclose(file) != 0)
        return 1;

    // 2. Initialiser l'en-tete
    BTreeHeader header = {
        .root_page = INVALID_PAGE,
        .page_count = 1
    };

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    // 3. Inserer les cles
    const char *keys[] = {
        "Alice", "Bob", "Charlie",
        "Hamza", "Karim", "Youssef"
    };

    const int64_t offsets[] = {
        0, 9, 16, 27, 36, 45
    };

    for (int i = 0; i < 6; i++)
    {
        if (!btree_disk_insert(
                TEST_FILE, keys[i], offsets[i]))
        {
            printf("Echec insertion : %s\n", keys[i]);
            return 1;
        }
    }

    // 4. Modifier l'offset de Bob
    if (!btree_disk_insert(TEST_FILE, "Bob", 99))
        return 1;

    // 5. Relire l'en-tete
    if (!btree_disk_read_header(
            TEST_FILE, &header))
        return 1;

    printf("Racine : page %u\n", header.root_page);
    printf("Nombre de pages : %u\n",
           header.page_count);

    // 6. Rechercher toutes les cles
    for (int i = 0; i < 6; i++)
    {
        int64_t found_offset = -1;

        if (!btree_disk_find_offset(
                TEST_FILE, keys[i], &found_offset))
            return 1;

        int64_t expected =
            (i == 1) ? 99 : offsets[i];

        if (found_offset != expected)
            return 1;

        printf("%s -> offset %lld\n",
               keys[i],
               (long long)found_offset);
    }

    // 7. Verifications finales
    int64_t unused;

    if (header.root_page != 2 ||
        header.page_count != 5 ||
        btree_disk_find_offset(
            TEST_FILE, "Inconnu", &unused))
    {
        printf("TEST ECHEC\n");
        return 1;
    }

    printf("TEST OK\n");
    return 0;
}
