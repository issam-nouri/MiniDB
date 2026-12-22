
#include <stdio.h>
#include <stdint.h>

#include "btree_disk.h"

#define TEST_FILE "data/alloc_test.btree"

int main(void)
{
    // Creer un fichier contenant la page 0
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

    // Initialiser l'en-tete d'un arbre vide
    BTreeHeader header = {
        .root_page = INVALID_PAGE,
        .page_count = 1
    };

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    // Allouer deux pages
    uint32_t page1;
    uint32_t page2;

    if (!btree_disk_allocate_node(TEST_FILE, &page1))
        return 1;

    if (!btree_disk_allocate_node(TEST_FILE, &page2))
        return 1;

    printf("Premiere page : %u\n", page1);
    printf("Deuxieme page : %u\n", page2);

    // Relire l'en-tete depuis le fichier
    if (!btree_disk_read_header(TEST_FILE, &header))
        return 1;

    printf("Nombre de pages : %u\n",
           header.page_count);

    // Verifier qu'on peut lire un noeud alloue
    BTreeNode node;

    if (!btree_disk_read_node(TEST_FILE, page2, &node))
        return 1;

    if (page1 != 1 || page2 != 2 ||
        header.page_count != 3 ||
        header.root_page != INVALID_PAGE ||
        node.key_count != 0 ||
        node.is_leaf != 1)
    {
        printf("TEST ECHEC\n");
        return 1;
    }

    printf("TEST OK\n");
    return 0;
}
