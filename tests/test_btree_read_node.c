
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "btree_disk.h"

#define TEST_FILE "data/index_node_test.btree"

int main(void)
{
    FILE *file = fopen(TEST_FILE, "wb");

    if (file == NULL)
    {
        perror("Creation du fichier");
        return 1;
    }

    unsigned char empty[BTREE_PAGE_SIZE] = {0};
    unsigned char page[BTREE_PAGE_SIZE] = {0};

    // Signature et propriétés du nœud
    memcpy(page, "BTN1", 4);

    page[4] = 1; // is_leaf
    page[5] = 2; // key_count

    // Deux clés
    memcpy(page + 6, "Alice", 6);
    memcpy(page + 56, "Bob", 4);

    // Offsets : Alice=0, Bob=9
    // Encodage little-endian sur 8 octets
    page[156 + 8] = 9;

    // Aucun enfant, car il s'agit d'une feuille
    memset(page + 180, 0xFF, 16);

    // Page 0 réservée, page 1 contenant notre nœud
    if (fwrite(empty, 1, sizeof(empty), file) != sizeof(empty) ||
        fwrite(page, 1, sizeof(page), file) != sizeof(page))
    {
        fclose(file);
        return 1;
    }

    if (fclose(file) != 0)
        return 1;

    BTreeNode node;

    if (!btree_disk_read_node(TEST_FILE, 1, &node))
    {
        printf("Erreur lecture du noeud\n");
        return 1;
    }

    printf("is_leaf = %u\n", (unsigned)node.is_leaf);
    printf("key_count = %u\n", (unsigned)node.key_count);

    for (uint32_t i = 0; i < node.key_count; i++)
    {
        printf("%s -> offset %lld\n",
               node.keys[i],
               (long long)node.data_offsets[i]);
    }

    if (node.is_leaf != 1 || node.key_count != 2 ||
        strcmp(node.keys[0], "Alice") != 0 ||
        strcmp(node.keys[1], "Bob") != 0 ||
        node.data_offsets[0] != 0 ||
        node.data_offsets[1] != 9)
    {
        printf("TEST ECHEC\n");
        return 1;
    }

    printf("TEST OK\n");
    return 0;
}
