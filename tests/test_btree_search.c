
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "btree_disk.h"

#define TEST_FILE "data/search_test.btree"

/* Preparer un noeud vide */
static void new_node(BTreeNode *node, uint8_t is_leaf)
{
    memset(node, 0, sizeof(*node));

    node->is_leaf = is_leaf;

    for (int i = 0; i < MAX_CHILDREN; i++)
        node->children[i] = INVALID_PAGE;
}

/* Tester une recherche */
static int test_find(
    const char *key,
    int expected_found,
    int64_t expected_offset
)
{
    int64_t offset = -1;

    int found = btree_disk_find_offset(
        TEST_FILE, key, &offset
    );

    if (found != expected_found ||
        (found && offset != expected_offset))
    {
        printf("ECHEC pour %s\n", key);
        return 0;
    }

    if (found)
        printf("%s -> offset %lld\n",
               key, (long long)offset);
    else
        printf("%s -> introuvable\n", key);

    return 1;
}

int main(void)
{
    /* 1. Creer le fichier avec une page 0 vide */
    FILE *file = fopen(TEST_FILE, "wb");

    if (file == NULL)
    {
        perror("Creation du fichier");
        return 1;
    }

    unsigned char page0[BTREE_PAGE_SIZE] = {0};

    size_t written =
        fwrite(page0, 1, sizeof(page0), file);

    int close_ok = fclose(file) == 0;

    if (written != sizeof(page0) || !close_ok)
        return 1;

    /* 2. Initialiser l'en-tete */
    BTreeHeader header = {
        .root_page = INVALID_PAGE,
        .page_count = 1
    };

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    /* 3. Allouer les pages */
    uint32_t left_page, right_page, root_page;

    if (!btree_disk_allocate_node(TEST_FILE, &left_page) ||
        !btree_disk_allocate_node(TEST_FILE, &right_page) ||
        !btree_disk_allocate_node(TEST_FILE, &root_page))
        return 1;

    /* 4. Creer les trois noeuds en RAM */
    BTreeNode left, right, root;

    new_node(&left, 1);
    left.key_count = 1;

    strcpy(left.keys[0], "Alice");
    left.data_offsets[0] = 0;

    new_node(&right, 1);
    right.key_count = 2;

    strcpy(right.keys[0], "Charlie");
    right.data_offsets[0] = 16;

    strcpy(right.keys[1], "Hamza");
    right.data_offsets[1] = 27;

    new_node(&root, 0);
    root.key_count = 1;

    strcpy(root.keys[0], "Bob");
    root.data_offsets[0] = 9;

    root.children[0] = left_page;
    root.children[1] = right_page;

    /* 5. Enregistrer les noeuds */
    if (!btree_disk_write_node(TEST_FILE, left_page, &left) ||
        !btree_disk_write_node(TEST_FILE, right_page, &right) ||
        !btree_disk_write_node(TEST_FILE, root_page, &root))
        return 1;

    /* 6. Enregistrer la nouvelle racine */
    if (!btree_disk_read_header(TEST_FILE, &header))
        return 1;

    header.root_page = root_page;

    if (!btree_disk_write_header(TEST_FILE, &header))
        return 1;

    printf("Racine : page %u\n", root_page);

    /* 7. Tester les recherches */
    if (!test_find("Alice", 1, 0) ||
        !test_find("Bob", 1, 9) ||
        !test_find("Charlie", 1, 16) ||
        !test_find("Hamza", 1, 27) ||
        !test_find("David", 0, 0))
        return 1;

    printf("TEST OK\n");

    return 0;
}
