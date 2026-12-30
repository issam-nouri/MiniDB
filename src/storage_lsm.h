#ifndef STORAGE_LSM_H
#define STORAGE_LSM_H

int storage_lsm_init(void);

int storage_lsm_set(const char *key, int value);

int storage_lsm_get(const char *key, int *value);

int storage_lsm_delete(const char *key);

/* Parcourir les donnees visibles */
int storage_lsm_foreach(int (*visit)(const char *key, int value, void *context), void *context);

void storage_lsm_close(void);

#endif