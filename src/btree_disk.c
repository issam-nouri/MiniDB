
#include "btree_disk.h"

#include <stdio.h>
#include <stdint.h>
#include <limits.h>
#include <string.h>

int btree_disk_read_page(
    const char *filename,
    uint32_t page_id,
    unsigned char buffer[BTREE_PAGE_SIZE]
)
{
    if (filename == NULL || buffer == NULL)
        return 0;

    // Calculer la position de la page
    uint64_t position =
        (uint64_t)page_id * BTREE_PAGE_SIZE;

    if (position > LONG_MAX)
        return 0;

    // Ouvrir le fichier en lecture binaire
    FILE *file = fopen(filename, "rb");

    if (file == NULL)
        return 0;

    // Se déplacer vers la page demandée
    if (fseek(file, (long)position, SEEK_SET) != 0)
    {
        fclose(file);
        return 0;
    }

    // Charger la page dans la RAM
    size_t bytes_read =
        fread(buffer, 1, BTREE_PAGE_SIZE, file);

    int close_ok = fclose(file) == 0;

    return bytes_read == BTREE_PAGE_SIZE && close_ok;
}


/* Lire un entier de 4 octets en little-endian */
static uint32_t read_u32(const unsigned char *p)
{
    uint32_t result = 0;

    for (int i = 0; i < 4; i++)
        result |= (uint32_t)p[i] << (8 * i);

    return result;
}



/* Lire un entier de 8 octets en little-endian */
static uint64_t read_u64(const unsigned char *p)
{
    uint64_t result = 0;

    for (int i = 0; i < 8; i++)
        result |= (uint64_t)p[i] << (8 * i);

    return result;
}



/* Charger et décoder un nœud du B-Tree */
int btree_disk_read_node(
    const char *filename,
    uint32_t page_id,
    BTreeNode *node
)
{
    if (node == NULL)
        return 0;

    unsigned char buffer[BTREE_PAGE_SIZE];

    // 1. Lire les 4096 octets
    if (!btree_disk_read_page(filename, page_id, buffer))
        return 0;

    // 2. Vérifier la signature de la page
    if (memcmp(buffer, "BTN1", 4) != 0)
        return 0;

    memset(node, 0, sizeof(*node));

    // 3. Lire les informations du nœud
    node->is_leaf = buffer[4];
    node->key_count = buffer[5];

    if (node->is_leaf > 1 ||
        node->key_count > MAX_KEYS)
        return 0;

    // 4. Récupérer les clés et leurs offsets
    for (uint32_t i = 0; i < node->key_count; i++)
    {
        memcpy(
            node->keys[i],
            buffer + 6 + i * KEY_SIZE,
            KEY_SIZE
        );

        // Vérifier la fin de chaîne
        if (memchr(node->keys[i], '\0', KEY_SIZE) == NULL)
            return 0;

        uint64_t raw_offset =
            read_u64(buffer + 156 + i * 8);

        if (raw_offset > INT64_MAX)
            return 0;

        node->data_offsets[i] = (int64_t)raw_offset;
    }

    // 5. Récupérer les numéros des pages enfants
    for (int i = 0; i < MAX_CHILDREN; i++)
    {
        node->children[i] =
            read_u32(buffer + 180 + i * 4);
    }

    return 1;
}



/* Écrire un entier de 4 octets */
static void write_u32(unsigned char *p, uint32_t value)
{
    for (int i = 0; i < 4; i++)
        p[i] = (unsigned char)(value >> (8 * i));
}

/* Écrire un entier de 8 octets */
static void write_u64(unsigned char *p, uint64_t value)
{
    for (int i = 0; i < 8; i++)
        p[i] = (unsigned char)(value >> (8 * i));
}

/* Écrire les 4096 octets d'une page */
static int btree_disk_write_page(
    const char *filename,
    uint32_t page_id,
    const unsigned char *buffer
)
{
    if (filename == NULL || buffer == NULL)
        return 0;

    uint64_t position =
        (uint64_t)page_id * BTREE_PAGE_SIZE;

    if (position > LONG_MAX)
        return 0;

    FILE *file = fopen(filename, "r+b");

    if (file == NULL)
        return 0;

    if (fseek(file, (long)position, SEEK_SET) != 0)
    {
        fclose(file);
        return 0;
    }

    size_t written =
        fwrite(buffer, 1, BTREE_PAGE_SIZE, file);

    int close_ok = (fclose(file) == 0);

    return written == BTREE_PAGE_SIZE && close_ok;
}

/* Convertir un nœud en page et l'écrire */
int btree_disk_write_node(
    const char *filename,
    uint32_t page_id,
    const BTreeNode *node
)
{
    if (node == NULL || page_id == 0)
        return 0;

    if (node->key_count > MAX_KEYS ||
        node->is_leaf > 1)
        return 0;

    unsigned char buffer[BTREE_PAGE_SIZE] = {0};

    // 1. Signature
    memcpy(buffer, "BTN1", 4);

    // 2. Informations générales
    buffer[4] = node->is_leaf;
    buffer[5] = (unsigned char)node->key_count;

    // 3. Clés et offsets
    for (uint32_t i = 0; i < node->key_count; i++)
    {
        const char *end =
            memchr(node->keys[i], '\0', KEY_SIZE);

        if (end == NULL || node->data_offsets[i] < 0)
            return 0;

        size_t len = (size_t)(end - node->keys[i]);

        memcpy(
            buffer + 6 + i * KEY_SIZE,
            node->keys[i],
            len + 1
        );

        write_u64(
            buffer + 156 + i * 8,
            (uint64_t)node->data_offsets[i]
        );
    }

    // 4. Numéros des pages enfants
    for (int i = 0; i < MAX_CHILDREN; i++)
    {
        write_u32(
            buffer + 180 + i * 4,
            node->children[i]
        );
    }

    // 5. Sauvegarde sur disque
    return btree_disk_write_page(
        filename, page_id, buffer
    );
}


/* Écrire les métadonnées dans la page 0 */
int btree_disk_write_header(
    const char *filename,
    const BTreeHeader *header
)
{
    if (header == NULL || header->page_count < 1)
        return 0;

    if (header->root_page != INVALID_PAGE &&
        (header->root_page == 0 ||
         header->root_page >= header->page_count))
        return 0;

    unsigned char buffer[BTREE_PAGE_SIZE] = {0};

    // Signature de l'en-tête
    memcpy(buffer, "BTH1", 4);

    // Numéro de la racine
    write_u32(buffer + 4, header->root_page);

    // Nombre total de pages
    write_u32(buffer + 8, header->page_count);

    // Taille d'une page
    write_u32(buffer + 12, BTREE_PAGE_SIZE);

    // Sauvegarder dans la page 0
    return btree_disk_write_page(
        filename, 0, buffer
    );
}


/* Lire les métadonnées depuis la page 0 */
int btree_disk_read_header(
    const char *filename,
    BTreeHeader *header
)
{
    if (header == NULL)
        return 0;

    unsigned char buffer[BTREE_PAGE_SIZE];

    // Charger la page 0
    if (!btree_disk_read_page(filename, 0, buffer))
        return 0;

    // Vérifier la signature
    if (memcmp(buffer, "BTH1", 4) != 0)
        return 0;

    // Vérifier la taille des pages
    if (read_u32(buffer + 12) != BTREE_PAGE_SIZE)
        return 0;

    header->root_page = read_u32(buffer + 4);
    header->page_count = read_u32(buffer + 8);

    if (header->page_count < 1)
        return 0;

    if (header->root_page != INVALID_PAGE &&
        (header->root_page == 0 ||
         header->root_page >= header->page_count))
        return 0;

    return 1;
}


int btree_disk_allocate_node(
    const char *filename,
    uint32_t *page_id
)
{
    if (filename == NULL || page_id == NULL)
        return 0;

    // 1. Lire les metadonnees
    BTreeHeader header;

    if (!btree_disk_read_header(filename, &header))
        return 0;

    // Eviter le depassement du compteur
    if (header.page_count == UINT32_MAX)
        return 0;

    // 2. Le prochain numero de page
    uint32_t new_id = header.page_count;

    // Verifier la taille du fichier
    uint64_t expected_size =
        (uint64_t)new_id * BTREE_PAGE_SIZE;

    if (expected_size > LONG_MAX)
        return 0;

    FILE *file = fopen(filename, "rb");

    if (file == NULL)
        return 0;

    if (fseek(file, 0, SEEK_END) != 0)
    {
        fclose(file);
        return 0;
    }

    long actual_size = ftell(file);
    int close_ok = (fclose(file) == 0);

    if (!close_ok || actual_size < 0 ||
        (uint64_t)actual_size != expected_size)
        return 0;

    // 3. Preparer un nouveau noeud vide
    BTreeNode node = {0};

    node.is_leaf = 1;
    node.key_count = 0;

    for (int i = 0; i < MAX_CHILDREN; i++)
        node.children[i] = INVALID_PAGE;

    // 4. Ecrire le noeud sur disque
    if (!btree_disk_write_node(
            filename, new_id, &node))
        return 0;

    // 5. Actualiser le nombre de pages
    header.page_count++;

    if (!btree_disk_write_header(filename, &header))
        return 0;

    // 6. Retourner le nouveau numero
    *page_id = new_id;

    return 1;
}


/* Contexte de lecture sur disque */
typedef struct
{
    const char *filename;
    uint32_t page_count;

} DiskReadContext;


/* Adaptateur : charger un noeud depuis le disque */
static int disk_read_node(
    void *context,
    uint32_t page_id,
    BTreeNode *node
)
{
    DiskReadContext *disk = context;

    if (page_id == 0 ||
        page_id >= disk->page_count)
        return 0;

    return btree_disk_read_node(
        disk->filename,
        page_id,
        node
    );
}


/* Rechercher une cle dans un B-Tree sur disque */
int btree_disk_find_offset(
    const char *filename,
    const char *key,
    int64_t *offset
)
{
    if (filename == NULL || key == NULL ||
        offset == NULL)
        return 0;

    BTreeHeader header;

    // Recuperer la racine depuis la page 0
    if (!btree_disk_read_header(filename, &header))
        return 0;

    if (header.root_page == INVALID_PAGE)
        return 0;

    DiskReadContext disk = {
        filename,
        header.page_count
    };

    // Appeler l'algorithme commun
    return btree_find_offset(
        header.root_page,
        key,
        offset,
        disk_read_node,
        &disk
    );
}


static int disk_write_node(
    void *context,
    uint32_t page_id,
    const BTreeNode *node
)
{
    DiskReadContext *disk = context;

    if (page_id == 0 ||
        page_id >= disk->page_count)
        return 0;

    return btree_disk_write_node(
        disk->filename,
        page_id,
        node
    );
}

int btree_disk_insert_no_split(
    const char *filename,
    const char *key,
    int64_t offset
)
{
    if (filename == NULL || key == NULL)
        return 0;

    BTreeHeader header;

    if (!btree_disk_read_header(filename, &header))
        return 0;

    if (header.root_page == INVALID_PAGE)
        return 0;

    DiskReadContext disk = {
        filename,
        header.page_count
    };

    return btree_insert_no_split(
        header.root_page,
        key,
        offset,
        disk_read_node,
        disk_write_node,
        &disk
    );
}


/* Allocation d'une page sur disque */
static int disk_allocate_node(
    void *context,
    uint32_t *new_id
)
{
    DiskReadContext *disk = context;

    if (!btree_disk_allocate_node(
            disk->filename, new_id))
        return 0;

    // Actualiser le contexte en RAM
    disk->page_count++;

    return 1;
}


/* Insertion complete dans le B-Tree persistant */
int btree_disk_insert(
    const char *filename,
    const char *key,
    int64_t offset
)
{
    if (filename == NULL || key == NULL)
        return 0;

    BTreeHeader header;

    if (!btree_disk_read_header(filename, &header))
        return 0;

    DiskReadContext disk = {
        filename,
        header.page_count
    };

    uint32_t root_page = header.root_page;

    // Algorithme commun
    if (!btree_insert(
            &root_page,
            key,
            offset,
            disk_read_node,
            disk_write_node,
            disk_allocate_node,
            &disk))
        return 0;

    // La racine a-t-elle change ?
    if (root_page != header.root_page)
    {
        // Relire les metadonnees actualisees
        if (!btree_disk_read_header(
                filename, &header))
            return 0;

        header.root_page = root_page;

        if (!btree_disk_write_header(
                filename, &header))
            return 0;
    }

    return 1;
}







