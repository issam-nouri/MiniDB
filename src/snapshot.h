#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include <stdint.h>

#define SNAPSHOT_MAGIC "MINIDB_SNAPSHOT_V1"

int snapshot_create(const char *filename, uint64_t sequence);
int snapshot_restore(const char *filename);
int snapshot_validate(const char *filename);
int snapshot_get_sequence(const char *filename, uint64_t *sequence);

#endif