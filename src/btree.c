
#include "btree.h"
#include <string.h>

/* Recherche d'une clé dans le B-Tree */
int btree_find_offset(
    uint32_t root_page,
    const char *key,
    int64_t *offset,
    BTreeReadNodeFn read_node,
    void *context
)
{
    if (key == NULL || offset == NULL ||
        read_node == NULL ||
        root_page == INVALID_PAGE)
    {
        return 0;
    }

    uint32_t page_id = root_page;

    while (page_id != INVALID_PAGE)
    {
        BTreeNode node;

        // 1. Charger le noeud courant
        if (!read_node(context, page_id, &node))
            return 0;

        if (node.key_count == 0 ||
            node.key_count > MAX_KEYS)
            return 0;

        // 2. Rechercher la position de la cle
        uint32_t i = 0;

        while (i < node.key_count &&
               strcmp(key, node.keys[i]) > 0)
        {
            i++;
        }

        // 3. La cle existe dans le noeud
        if (i < node.key_count &&
            strcmp(key, node.keys[i]) == 0)
        {
            *offset = node.data_offsets[i];
            return 1;
        }

        // 4. La cle est absente d'une feuille
        if (node.is_leaf)
            return 0;

        // 5. Descendre vers l'enfant approprie
        page_id = node.children[i];
    }

    return 0;
}


int btree_insert_no_split(
    uint32_t root_page,
    const char *key,
    int64_t offset,
    BTreeReadNodeFn read_node,
    BTreeWriteNodeFn write_node,
    void *context
)
{
    if (key == NULL ||
        read_node == NULL ||
        write_node == NULL ||
        root_page == INVALID_PAGE ||
        root_page == 0 ||
        offset < 0 ||
        strlen(key) == 0 ||
        strlen(key) >= KEY_SIZE)
        return 0;

    uint32_t page_id = root_page;

    while (page_id != INVALID_PAGE)
    {
        BTreeNode node;

        // 1. Charger le noeud
        if (!read_node(context, page_id, &node))
            return 0;

        if (node.key_count > MAX_KEYS ||
            node.is_leaf > 1)
            return 0;

        // 2. Trouver la position de la cle
        uint32_t i = 0;

        while (i < node.key_count &&
               strcmp(key, node.keys[i]) > 0)
        {
            i++;
        }

        // 3. Cle existante : actualiser l'offset
        if (i < node.key_count &&
            strcmp(key, node.keys[i]) == 0)
        {
            node.data_offsets[i] = offset;

            return write_node(
                context, page_id, &node
            ) ? 1 : 0;
        }

        // 4. Si nous sommes dans une feuille
        if (node.is_leaf)
        {
            // Pas de place : split plus tard
            if (node.key_count == MAX_KEYS)
                return 2;

            // Decaler les cles vers la droite
            for (uint32_t j = node.key_count;
                 j > i; j--)
            {
                memcpy(
                    node.keys[j],
                    node.keys[j - 1],
                    KEY_SIZE
                );

                node.data_offsets[j] =
                    node.data_offsets[j - 1];
            }

            // Inserer la nouvelle cle
            memset(node.keys[i], 0, KEY_SIZE);
            strcpy(node.keys[i], key);

            node.data_offsets[i] = offset;
            node.key_count++;

            // Sauvegarder le noeud
            return write_node(
                context, page_id, &node
            ) ? 1 : 0;
        }

        // 5. Sinon, descendre vers un enfant
        page_id = node.children[i];
    }

    return 0;
}


/* Diviser un enfant plein d'un noeud parent */
static int btree_split_child(
    uint32_t parent_page,
    BTreeNode *parent,
    uint32_t i,
    BTreeReadNodeFn read_node,
    BTreeWriteNodeFn write_node,
    BTreeAllocNodeFn allocate_node,
    void *context
)
{
    if (parent->key_count >= MAX_KEYS ||
        i > parent->key_count)
        return 0;

    uint32_t left_page = parent->children[i];

    if (left_page == INVALID_PAGE)
        return 0;

    BTreeNode left;

    if (!read_node(context, left_page, &left) ||
        left.key_count != MAX_KEYS)
        return 0;

    // 1. Allouer le nouveau noeud droit
    uint32_t right_page;

    if (!allocate_node(context, &right_page))
        return 0;

    BTreeNode right = {0};

    right.is_leaf = left.is_leaf;
    right.key_count = BTREE_T - 1;

    for (int j = 0; j < MAX_CHILDREN; j++)
        right.children[j] = INVALID_PAGE;

    // 2. Deplacer les dernieres cles vers la droite
    for (int j = 0; j < BTREE_T - 1; j++)
    {
        memcpy(
            right.keys[j],
            left.keys[j + BTREE_T],
            KEY_SIZE
        );

        right.data_offsets[j] =
            left.data_offsets[j + BTREE_T];
    }

    // 3. Deplacer les enfants si noeud interne
    if (!left.is_leaf)
    {
        for (int j = 0; j < BTREE_T; j++)
        {
            right.children[j] =
                left.children[j + BTREE_T];

            left.children[j + BTREE_T] =
                INVALID_PAGE;
        }
    }

    // 4. Sauvegarder la cle mediane
    char median_key[KEY_SIZE];

    memcpy(
        median_key,
        left.keys[BTREE_T - 1],
        KEY_SIZE
    );

    int64_t median_offset =
        left.data_offsets[BTREE_T - 1];

    left.key_count = BTREE_T - 1;

    // 5. Decaler les enfants du parent
    for (uint32_t j = parent->key_count + 1;
         j > i + 1; j--)
    {
        parent->children[j] =
            parent->children[j - 1];
    }

    parent->children[i + 1] = right_page;

    // 6. Decaler les cles du parent
    for (uint32_t j = parent->key_count;
         j > i; j--)
    {
        memcpy(
            parent->keys[j],
            parent->keys[j - 1],
            KEY_SIZE
        );

        parent->data_offsets[j] =
            parent->data_offsets[j - 1];
    }

    // 7. Promouvoir la mediane
    memcpy(parent->keys[i], median_key, KEY_SIZE);

    parent->data_offsets[i] = median_offset;
    parent->key_count++;

    // 8. Sauvegarder les trois noeuds
    return write_node(context, right_page, &right) &&
           write_node(context, left_page, &left) &&
           write_node(context, parent_page, parent);
}


int btree_insert(
    uint32_t *root_page,
    const char *key,
    int64_t offset,
    BTreeReadNodeFn read_node,
    BTreeWriteNodeFn write_node,
    BTreeAllocNodeFn allocate_node,
    void *context
)
{
    if (!root_page || !key || !read_node ||
        !write_node || !allocate_node ||
        offset < 0 || key[0] == '\0' ||
        strlen(key) >= KEY_SIZE)
        return 0;

    // CAS 1 : l'arbre est vide
    if (*root_page == INVALID_PAGE)
    {
        uint32_t new_root;

        if (!allocate_node(context, &new_root))
            return 0;

        BTreeNode root = {0};

        root.is_leaf = 1;
        root.key_count = 1;

        for (int j = 0; j < MAX_CHILDREN; j++)
            root.children[j] = INVALID_PAGE;

        strcpy(root.keys[0], key);
        root.data_offsets[0] = offset;

        if (!write_node(context, new_root, &root))
            return 0;

        *root_page = new_root;
        return 1;
    }

    // CAS 2 : verifier la racine
    BTreeNode root;

    if (!read_node(context, *root_page, &root) ||
        root.key_count > MAX_KEYS)
        return 0;

    // Si la racine est pleine, creer une nouvelle racine
    if (root.key_count == MAX_KEYS)
    {
        uint32_t new_root_page;

        if (!allocate_node(context, &new_root_page))
            return 0;

        BTreeNode new_root = {0};

        new_root.is_leaf = 0;

        for (int j = 0; j < MAX_CHILDREN; j++)
            new_root.children[j] = INVALID_PAGE;

        new_root.children[0] = *root_page;

        if (!btree_split_child(
                new_root_page, &new_root, 0,
                read_node, write_node,
                allocate_node, context))
            return 0;

        *root_page = new_root_page;
    }

    // CAS 3 : descendre dans l'arbre
    uint32_t current_page = *root_page;

    while (current_page != INVALID_PAGE)
    {
        BTreeNode node;

        if (!read_node(context, current_page, &node) ||
            node.key_count > MAX_KEYS)
            return 0;

        uint32_t i = 0;

        // Trouver la bonne position
        while (i < node.key_count &&
               strcmp(key, node.keys[i]) > 0)
        {
            i++;
        }

        // Cle deja existante : mise a jour
        if (i < node.key_count &&
            strcmp(key, node.keys[i]) == 0)
        {
            node.data_offsets[i] = offset;

            return write_node(
                context, current_page, &node
            );
        }

        // Insertion dans une feuille
        if (node.is_leaf)
        {
            if (node.key_count == MAX_KEYS)
                return 0;

            for (uint32_t j = node.key_count;
                 j > i; j--)
            {
                memcpy(
                    node.keys[j],
                    node.keys[j - 1],
                    KEY_SIZE
                );

                node.data_offsets[j] =
                    node.data_offsets[j - 1];
            }

            strcpy(node.keys[i], key);
            node.data_offsets[i] = offset;
            node.key_count++;

            return write_node(
                context, current_page, &node
            );
        }

        // Descendre vers l'enfant
        uint32_t child_page = node.children[i];

        if (child_page == INVALID_PAGE)
            return 0;

        BTreeNode child;

        if (!read_node(context, child_page, &child) ||
            child.key_count > MAX_KEYS)
            return 0;

        // Diviser l'enfant s'il est plein
        if (child.key_count == MAX_KEYS)
        {
            if (!btree_split_child(
                    current_page, &node, i,
                    read_node, write_node,
                    allocate_node, context))
                return 0;

            int cmp = strcmp(key, node.keys[i]);

            if (cmp == 0)
            {
                node.data_offsets[i] = offset;

                return write_node(
                    context, current_page, &node
                );
            }

            if (cmp > 0)
                i++;
        }

        current_page = node.children[i];
    }

    return 0;
}


