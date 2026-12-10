#ifndef BTREE_DISK_H
#define BTREE_DISK_H

#include <stdint.h>
#include "btree.h"

#define BTREE_PAGE_SIZE 4096U

int btree_disk_read_page(
    const char *filename,
    uint32_t page_id,
    unsigned char buffer[BTREE_PAGE_SIZE]
);

int btree_disk_read_node(
    const char *filename,
    uint32_t page_id,
    BTreeNode *node
);

/* Déclaration de la fonction d'écriture */
int btree_disk_write_node(
    const char *filename,
    uint32_t page_id,
    const BTreeNode *node
);

int btree_disk_write_header(
    const char *filename,
    const BTreeHeader *header
);

int btree_disk_read_header(
    const char *filename,
    BTreeHeader *header
);

int btree_disk_allocate_node(
    const char *filename,
    uint32_t *page_id
);

int btree_disk_find_offset(
    const char *filename,
    const char *key,
    int64_t *offset
);

int btree_disk_insert_no_split(
    const char *filename,
    const char *key,
    int64_t offset
);

int btree_disk_insert(
    const char *filename,
    const char *key,
    int64_t offset
);



#endif