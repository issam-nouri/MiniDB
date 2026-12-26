#include "btree_ram.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Les identifiants des noeuds commencent a 1, comme les pages disque. */
void btree_ram_init(BTreeRam *tree)
{
    if (tree == NULL)
        return;

    tree->nodes = NULL;
    tree->root_page = INVALID_PAGE;
    tree->next_page = 1;
    tree->capacity = 0;
    tree->count = 0;
}

static int ram_read_node(void *context, uint32_t page_id, BTreeNode *node)
{
    BTreeRam *tree = context;

    if (tree == NULL || node == NULL ||
        page_id == 0 || page_id >= tree->next_page)
        return 0;

    *node = tree->nodes[page_id];
    return 1;
}

static int ram_write_node(void *context, uint32_t page_id, const BTreeNode *node)
{
    BTreeRam *tree = context;

    if (tree == NULL || node == NULL ||
        page_id == 0 || page_id >= tree->next_page)
        return 0;

    tree->nodes[page_id] = *node;
    return 1;
}

/* Agrandir le tableau quand on a besoin d'un nouveau noeud. */
static int ram_allocate_node(void *context, uint32_t *new_page_id)
{
    BTreeRam *tree = context;

    if (tree == NULL || new_page_id == NULL ||
        tree->next_page == UINT32_MAX)
        return 0;

    if (tree->next_page >= tree->capacity)
    {
        uint32_t new_capacity;

        if (tree->capacity == 0)
            new_capacity = 8;
        else if (tree->capacity <= UINT32_MAX / 2)
            new_capacity = tree->capacity * 2;
        else
            return 0;

        size_t bytes = (size_t)new_capacity * sizeof(BTreeNode);
        if (bytes / sizeof(BTreeNode) != new_capacity)
            return 0;

        BTreeNode *new_nodes = realloc(tree->nodes, bytes);

        if (new_nodes == NULL)
            return 0;

        tree->nodes = new_nodes;
        tree->capacity = new_capacity;
    }

    *new_page_id = tree->next_page++;
    memset(&tree->nodes[*new_page_id], 0, sizeof(BTreeNode));
    return 1;
}

/* L'algorithme commun attend un offset positif. On encode donc les int. */
static int64_t encode_value(int value)
{
    return (int64_t)value - (int64_t)INT_MIN;
}

static int decode_value(int64_t encoded, int *value)
{
    int64_t decoded = encoded + (int64_t)INT_MIN;

    if (decoded < INT_MIN || decoded > INT_MAX)
        return 0;

    *value = (int)decoded;
    return 1;
}

int btree_ram_set(BTreeRam *tree, const char *key, int value)
{
    if (tree == NULL || key == NULL || key[0] == '\0' || strlen(key) >= KEY_SIZE)
        return 0;

    int64_t previous;
    int exists = btree_find_offset(tree->root_page, key, &previous, ram_read_node, tree);

    if (!btree_insert(&tree->root_page, key, encode_value(value), ram_read_node, ram_write_node, ram_allocate_node, tree))
        return 0;

    if (!exists)
        tree->count++;

    return 1;
}

/* Marquer une cle comme supprimee dans le btree ram */
int btree_ram_delete(BTreeRam *tree, const char *key)
{
    if (tree == NULL || key == NULL || key[0] == '\0' || strlen(key) >= KEY_SIZE)
        return 0;

    int64_t previous;

    int exists = btree_find_offset(
        tree->root_page, key, &previous, ram_read_node, tree);

    if (!btree_insert(&tree->root_page, key, INT64_MAX, ram_read_node, ram_write_node, ram_allocate_node, tree))
        return 0;

    if (!exists)
        tree->count++;

    return 1;
}

int btree_ram_get(const BTreeRam *tree, const char *key, int *value)
{
    if (tree == NULL || key == NULL || value == NULL ||
        key[0] == '\0' || strlen(key) >= KEY_SIZE)
        return 0;

    int64_t encoded;

    if (!btree_find_offset(tree->root_page, key, &encoded,
                           ram_read_node, (void *)tree))
        return 0;

    return decode_value(encoded, value);
}

/* verifier si une cle existe ou est supprimee */
int btree_ram_get_status(const BTreeRam *tree, const char *key, int *value)
{
    if (tree == NULL || key == NULL || value == NULL ||
        key[0] == '\0' || strlen(key) >= KEY_SIZE)
        return 0;

    int64_t encoded;

    if (!btree_find_offset(tree->root_page, key, &encoded, ram_read_node, (void *)tree))
        return 0;

    if (encoded == INT64_MAX)
        return 2;

    return decode_value(encoded, value);
}

/* Parcours croissant, utile pour ecrire une SSTable triee plus tard. */
static int ram_visit_node(const BTreeRam *tree,
                          uint32_t page_id,
                          BTreeRamVisitRawFn visit,
                          void *context)
{
    if (page_id == 0 || page_id >= tree->next_page)
        return 0;

    const BTreeNode *node = &tree->nodes[page_id];

    for (uint32_t i = 0; i < node->key_count; i++)
    {
        if (!node->is_leaf &&
            !ram_visit_node(tree, node->children[i], visit, context))
            return 0;

        int value = 0;
        int deleted = (node->data_offsets[i] == INT64_MAX);

        if (!deleted && !decode_value(node->data_offsets[i], &value))
            return 0;

        if (!visit(node->keys[i], value, deleted, context))
            return 0;
    }

    if (!node->is_leaf)
        return ram_visit_node(tree, node->children[node->key_count],
                              visit, context);

    return 1;
}

/* Parcours interne incluant les tombstones */
int btree_ram_foreach_raw(const BTreeRam *tree,
                          BTreeRamVisitRawFn visit,
                          void *context)
{
    if (tree == NULL || visit == NULL)
        return 0;

    if (tree->root_page == INVALID_PAGE)
        return 1;

    return ram_visit_node(tree, tree->root_page, visit, context);
}

/* Contexte du parcours des cles visibles */
typedef struct
{
    BTreeRamVisitFn visit;
    void *context;
} RamVisibleContext;


/* Ignorer les cles supprimees */
static int ram_visible(
    const char *key,
    int value,
    int deleted,
    void *context)
{
    RamVisibleContext *ctx = context;

    if (deleted)
        return 1;

    return ctx->visit(key, value, ctx->context);
}


/* Parcours public compatible avec le moteur commun */
int btree_ram_foreach(
    const BTreeRam *tree,
    BTreeRamVisitFn visit,
    void *context)
{
    if (visit == NULL)
        return 0;

    RamVisibleContext ctx = {visit, context};

    return btree_ram_foreach_raw(tree, ram_visible, &ctx);
}

void btree_ram_free(BTreeRam *tree)
{
    if (tree == NULL)
        return;

    free(tree->nodes);
    btree_ram_init(tree);
}
