
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "btree_disk.h"

#define TEST_FILE "data/index_test.btree"

int main(void)
{
    // Préparer un fichier avec une page 0 réservée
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

    // Créer un nœud en RAM
    BTreeNode node = {0};

    node.is_leaf = 1;
    node.key_count = 2;

    strcpy(node.keys[0], "Alice");
    strcpy(node.keys[1], "Bob");

    node.data_offsets[0] = 0;
    node.data_offsets[1] = 9;

    for (int i = 0; i < MAX_CHILDREN; i++)
        node.children[i] = INVALID_PAGE;

    // Écrire le nœud dans la page 1
    if (!btree_disk_write_node(TEST_FILE, 1, &node))
    {
        printf("Erreur ecriture\n");
        return 1;
    }

    printf("Noeud ecrit sur disque.\n");

    // Relire le nœud depuis le disque
    BTreeNode loaded;

    if (!btree_disk_read_node(TEST_FILE, 1, &loaded))
    {
        printf("Erreur lecture\n");
        return 1;
    }

    // Vérifier les données relues
    if (loaded.is_leaf != 1 ||
        loaded.key_count != 2 ||
        strcmp(loaded.keys[0], "Alice") != 0 ||
        strcmp(loaded.keys[1], "Bob") != 0 ||
        loaded.data_offsets[0] != 0 ||
        loaded.data_offsets[1] != 9)
    {
        printf("TEST ECHEC\n");
        return 1;
    }

    for (uint32_t i = 0; i < loaded.key_count; i++)
    {
        printf("%s -> offset %lld\n",
               loaded.keys[i],
               (long long)loaded.data_offsets[i]);
    }

    printf("TEST OK\n");

    return 0;
}
