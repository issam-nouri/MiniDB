
#ifndef LSM_TREE_H
#define LSM_TREE_H

#include <stddef.h>
#include <sys/stat.h>
#include "btree_ram.h"

#define LSM_KEY_SIZE 50
#define LSM_WAL_PATH "data/lsm.wal"
#define LSM_SSTABLE_DIR "data/sstables"

/* Le moteur LSM-Tree */
typedef struct LSMTree {
    BTreeRam memtable;
} LSMTree;

/* Initialisation */
int lsm_tree_init(LSMTree *tree);

/* Insertion ou mise a jour */
int lsm_tree_set(LSMTree *tree, const char *key, int value);

/* Recherche */
int lsm_tree_get(const LSMTree *tree, const char *key, int *value);

/* Liberation de la memoire */
void lsm_tree_close(LSMTree *tree);

/* Ecrire la MemTable dans une nouvelle SSTable */
int lsm_tree_write_sstable(const LSMTree *tree);

/* Flush manuel */
int lsm_tree_flush(LSMTree *tree);

#endif
