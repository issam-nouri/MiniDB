#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include <stdint.h>

#define SNAPSHOT_MAGIC          "MINIDB_SNAPSHOT_V1"
#define SNAPSHOT_MAX_KEY_LEN    255
#define SNAPSHOT_MAX_FILE_BYTES (64ULL * 1024ULL * 1024ULL) /* 64 MiB */
#define SNAPSHOT_MAX_ENTRIES    1000000ULL

/* Snapshot return convention: 0 = success, -1 = error */
int snapshot_create(const char *filename, uint64_t sequence);
int snapshot_restore(const char *filename);
int snapshot_validate(const char *filename);
int snapshot_get_sequence(const char *filename, uint64_t *sequence);

#endif