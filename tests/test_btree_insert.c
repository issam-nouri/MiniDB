
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "btree_disk.h"

#define TEST_FILE "data/insert_test.btree"

int main(void)
{
    // 1. Creer la page 0
    FILE *file = fopen(TEST_FILE, "wb");

    if (file == NULL)
        return 1;

    unsigned char page[BTREE_PAGE_SIZE] = {0};

    size_t n = fwrite(page, 1, sizeof(page), file);
    int close_ok = fclose(file) == 0;

    if (n != sizeof(page) || !close_ok)
        return 1;

    // 2. Initialiser l'en-tete
    BTreeHeader header = {
        .root_page = INVALID_PAGE,
        .page_count = 1
    };

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    // 3. Allouer une racine vide
    uint32_t root_page;

    if (!btree_disk_allocate_node(
            TEST_FILE, &root_page))
        return 1;

    if (!btree_disk_read_header(TEST_FILE, &header))
        return 1;

    header.root_page = root_page;

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    // 4. Inserer les cles
    if (btree_disk_insert_no_split(
            TEST_FILE, "Charlie", 16) != 1)
        return 1;

    if (btree_disk_insert_no_split(
            TEST_FILE, "Alice", 0) != 1)
        return 1;

    if (btree_disk_insert_no_split(
            TEST_FILE, "Bob", 9) != 1)
        return 1;

    // 5. Mettre a jour Bob
    if (btree_disk_insert_no_split(
            TEST_FILE, "Bob", 70) != 1)
        return 1;

    // 6. Tester le cas d'une feuille pleine
    int status = btree_disk_insert_no_split(
        TEST_FILE, "David", 90
    );

    printf("Insertion David : %d\n", status);

    if (status != 2)
        return 1;

    // 7. Relire la racine depuis le disque
    BTreeNode root;

    if (!btree_disk_read_node(
            TEST_FILE, root_page, &root))
        return 1;

    printf("Nombre de cles : %u\n", root.key_count);

    for (uint32_t i = 0; i < root.key_count; i++)
    {
        printf("%s -> offset %lld\n",
               root.keys[i],
               (long long)root.data_offsets[i]);
    }

    // 8. Verification automatique
    if (root.key_count != 3 ||
        strcmp(root.keys[0], "Alice") != 0 ||
        strcmp(root.keys[1], "Bob") != 0 ||
        strcmp(root.keys[2], "Charlie") != 0 ||
        root.data_offsets[1] != 70)
        return 1;

    printf("TEST OK\n");
    return 0;
}
