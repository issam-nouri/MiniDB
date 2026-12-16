
#ifndef BTREE_H
#define BTREE_H

#include <stdint.h>

#define BTREE_T 2
#define MAX_KEYS (2 * BTREE_T - 1)
#define MAX_CHILDREN (2 * BTREE_T)
#define KEY_SIZE 50

#define INVALID_PAGE UINT32_MAX

typedef struct
{
    uint8_t is_leaf;
    uint32_t key_count;

    char keys[MAX_KEYS][KEY_SIZE];

    int64_t data_offsets[MAX_KEYS];

    uint32_t children[MAX_CHILDREN];

} BTreeNode;

typedef struct
{
    uint32_t root_page;
    uint32_t page_count;
} BTreeHeader;

typedef int (*BTreeReadNodeFn)(
    void *context,
    uint32_t page_id,
    BTreeNode *node
);

int btree_find_offset(
    uint32_t root_page,
    const char *key,
    int64_t *offset,
    BTreeReadNodeFn read_node,
    void *context
);


typedef int (*BTreeWriteNodeFn)(
    void *context,
    uint32_t page_id,
    const BTreeNode *node
);

/*
Retour :
0 = erreur
1 = insertion ou mise a jour reussie
2 = noeud feuille plein (split necessaire)
*/
int btree_insert_no_split(
    uint32_t root_page,
    const char *key,
    int64_t offset,
    BTreeReadNodeFn read_node,
    BTreeWriteNodeFn write_node,
    void *context
);



typedef int (*BTreeAllocNodeFn)(
    void *context,
    uint32_t *new_page_id
);

int btree_insert(
    uint32_t *root_page,
    const char *key,
    int64_t offset,
    BTreeReadNodeFn read_node,
    BTreeWriteNodeFn write_node,
    BTreeAllocNodeFn allocate_node,
    void *context
);

#endif
