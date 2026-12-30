
#ifndef LSM_TREE_H
#define LSM_TREE_H

#include <stddef.h>
#include <sys/stat.h>
#include "btree_ram.h"

#define LSM_KEY_SIZE 50
#define LSM_WAL_PATH "data/lsm.wal"
#define LSM_SSTABLE_DIR "data/sstables"
#define LSM_MEMTABLE_MAX_KEYS 100
#define LSM_COMPACTION_THRESHOLD 4

/* Le moteur LSM-tree */
typedef struct LSMTree {
    BTreeRam memtable;

    /* Etat du moteur apres un echec de restauration
       0 = moteur operationnel
       1 = moteur bloque, restauration necessaire */
    int blocked;

} LSMTree;

/* Initialisation */
int lsm_tree_init(LSMTree *tree);

/* Insertion ou mise a jour */
int lsm_tree_set(LSMTree *tree, const char *key, int value);

/* Suppression d'une cle */
int lsm_tree_delete(LSMTree *tree, const char *key);

/* Recherche */
int lsm_tree_get(const LSMTree *tree, const char *key, int *value);

/* Liberation de la memoire */
void lsm_tree_close(LSMTree *tree);

/* Ecrire la memtable dans une nouvelle sstable */
int lsm_tree_write_sstable(const LSMTree *tree);

/* Flush manuel */
int lsm_tree_flush(LSMTree *tree);

/* Compaction manuelle des SSTables */
int lsm_tree_compact(LSMTree *tree);

/*
 * Reinitialiser le moteur LSM-tree avant la restauration
 * d'un snapshot.
 *
 * - Vider la MemTable.
 * - Archiver les SSTables et le WAL existants.
 * - Preserver les fichiers des autres moteurs.
 *
 * Precondition : moteur initialise et acces exclusif.
 *
 * Retour :
 * 1 = succes
 * 0 = echec
 */
int lsm_tree_clear(LSMTree *tree);

/* Parcourir toutes les donnees visibles du LSM-tree
   sans doublons et sans les cles supprimees */
int lsm_tree_foreach(
    const LSMTree *tree,
    int (*visit)(
        const char *key,
        int value,
        void *context
    ),
    void *context
);

#endif
