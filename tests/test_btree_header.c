
#include <stdio.h>
#include <string.h>

#include "btree_disk.h"

#define TEST_FILE "data/header_test.btree"

int main(void)
{
    // 1. Créer un fichier avec une page 0 vide
    FILE *file = fopen(TEST_FILE, "wb");

    if (file == NULL)
    {
        perror("Creation fichier");
        return 1;
    }

    unsigned char empty[BTREE_PAGE_SIZE] = {0};

    if (fwrite(empty, 1, sizeof(empty), file)
        != sizeof(empty))
    {
        fclose(file);
        return 1;
    }

    if (fclose(file) != 0)
        return 1;

    // 2. Préparer la racine
    BTreeNode root = {0};

    root.is_leaf = 1;
    root.key_count = 1;

    strcpy(root.keys[0], "Alice");
    root.data_offsets[0] = 0;

    for (int i = 0; i < MAX_CHILDREN; i++)
        root.children[i] = INVALID_PAGE;

    // 3. Écrire la racine dans la page 1
    if (!btree_disk_write_node(TEST_FILE, 1, &root))
        return 1;

    // 4. Écrire l'en-tête dans la page 0
    BTreeHeader header;

    header.root_page = 1;
    header.page_count = 2;

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    // 5. Relire les métadonnées
    BTreeHeader loaded_header;

    if (!btree_disk_read_header(
            TEST_FILE, &loaded_header))
        return 1;

    printf("Root page : %u\n",
           loaded_header.root_page);

    printf("Page count : %u\n",
           loaded_header.page_count);

    // 6. Retrouver automatiquement la racine
    BTreeNode loaded_root;

    if (!btree_disk_read_node(
            TEST_FILE,
            loaded_header.root_page,
            &loaded_root))
        return 1;

    printf("Cle racine : %s\n",
           loaded_root.keys[0]);

    // 7. Vérifier
    if (loaded_header.root_page != 1 ||
        loaded_header.page_count != 2 ||
        loaded_root.key_count != 1 ||
        strcmp(loaded_root.keys[0], "Alice") != 0)
    {
        printf("TEST ECHEC\n");
        return 1;
    }

    printf("TEST OK\n");
    return 0;
}
