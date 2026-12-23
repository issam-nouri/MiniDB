#include "snapshot.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SNAP_LINE_MAX 1024

// Storage engine hooks (provided by storage.c during integration, mocked in unit tests)
extern int storage_foreach(int (*visit)(const char *key, int value, void *context), void *context);
extern int storage_set(const char *key, int value);
extern int storage_clear(void);

typedef struct {
    char *key;
    int   value;
} SnapEntry;

typedef struct {
    SnapEntry *items;
    size_t     count;
    size_t     capacity;
} SnapList;

// ============================================================================
// INTERNAL HELPERS
// ============================================================================

static void snap_list_free(SnapList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].key);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

static int snap_list_push(SnapList *list, const char *key, int value) {
    if (!key || key[0] == '\0') return -1;

    if (list->count == list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 64 : list->capacity * 2;
        SnapEntry *grown = (SnapEntry *)realloc(list->items, new_cap * sizeof(SnapEntry));
        if (!grown) return -1;
        list->items = grown;
        list->capacity = new_cap;
    }

    size_t len = strlen(key);
    char *copy = (char *)malloc(len + 1);
    if (!copy) return -1;
    memcpy(copy, key, len + 1);

    list->items[list->count].key = copy;
    list->items[list->count].value = value;
    list->count++;
    return 0;
}

// Callback passed to storage_foreach()
static int collect_entry_cb(const char *key, int value, void *context) {
    SnapList *list = (SnapList *)context;
    return snap_list_push(list, key, value);
}

// Reads one line, strips \r and \n, and rejects truncated lines
static int read_line_strict(FILE *fp, char *buf, size_t size) {
    if (!fgets(buf, (int)size, fp)) {
        return 0; // EOF or read error
    }
    size_t len = strlen(buf);
    if (len == size - 1 && buf[len - 1] != '\n' && !feof(fp)) {
        return -1; // Line exceeded buffer
    }
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
    return 1;
}

static bool parse_u64_strict(const char *str, uint64_t *out) {
    if (!str || *str == '\0' || *str == '-' || *str == '+') return false;
    errno = 0;
    char *end = NULL;
    unsigned long long val = strtoull(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0') return false;
    *out = (uint64_t)val;
    return true;
}

static bool parse_int_strict(const char *str, int *out) {
    if (!str || *str == '\0') return false;
    errno = 0;
    char *end = NULL;
    long val = strtol(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0') return false;
    if (val < INT_MIN || val > INT_MAX) return false;
    *out = (int)val;
    return true;
}

// Parses and validates the 3-line header:
//   MINIDB_SNAPSHOT_V1
//   SEQUENCE <u64>
//   COUNT <u64>
static int parse_snapshot_header(FILE *fp, uint64_t *seq_out, uint64_t *count_out) {
    char line[SNAP_LINE_MAX];

    // 1. Magic line
    if (read_line_strict(fp, line, sizeof(line)) != 1) return -1;
    if (strcmp(line, SNAPSHOT_MAGIC) != 0) return -1;

    // 2. SEQUENCE line
    if (read_line_strict(fp, line, sizeof(line)) != 1) return -1;
    if (strncmp(line, "SEQUENCE ", 9) != 0) return -1;
    if (!parse_u64_strict(line + 9, seq_out)) return -1;

    // 3. COUNT line
    if (read_line_strict(fp, line, sizeof(line)) != 1) return -1;
    if (strncmp(line, "COUNT ", 6) != 0) return -1;
    if (!parse_u64_strict(line + 6, count_out)) return -1;

    return 0;
}

// Parses one "<key> <value>" line strictly
static int parse_entry_line(const char *line, char *key_out, size_t key_cap, int *val_out) {
    const char *space = strchr(line, ' ');
    if (!space || space == line) return -1;

    size_t key_len = (size_t)(space - line);
    if (key_len >= key_cap) return -1;

    memcpy(key_out, line, key_len);
    key_out[key_len] = '\0';

    if (!parse_int_strict(space + 1, val_out)) return -1;
    return 0;
}

// ============================================================================
// PUBLIC SNAPSHOT API
// ============================================================================

int snapshot_get_sequence(const char *filename, uint64_t *sequence) {
    if (!filename || !sequence) return -1;

    FILE *fp = fopen(filename, "rb");
    if (!fp) return -1;

    uint64_t seq = 0, count = 0;
    int status = parse_snapshot_header(fp, &seq, &count);
    fclose(fp);

    if (status != 0) return -1;
    *sequence = seq;
    return 0;
}

int snapshot_validate(const char *filename) {
    if (!filename) return -1;

    FILE *fp = fopen(filename, "rb");
    if (!fp) return -1;

    uint64_t seq = 0, expected_count = 0;
    if (parse_snapshot_header(fp, &seq, &expected_count) != 0) {
        fclose(fp);
        return -1;
    }

    char line[SNAP_LINE_MAX];
    char key_buf[SNAP_LINE_MAX];
    uint64_t actual_count = 0;

    while (true) {
        int r = read_line_strict(fp, line, sizeof(line));
        if (r == 0) break;      // Clean EOF
        if (r < 0) {
            fclose(fp);
            return -1;          // Line too long
        }

        int val = 0;
        if (parse_entry_line(line, key_buf, sizeof(key_buf), &val) != 0) {
            fclose(fp);
            return -1;          // Corrupted entry
        }
        actual_count++;
        if (actual_count > expected_count) {
            fclose(fp);
            return -1;          // Extra trailing lines
        }
    }

    bool read_err = (ferror(fp) != 0);
    fclose(fp);

    if (read_err || actual_count != expected_count) {
        return -1;              // Truncated / incomplete file
    }
    return 0;
}

int snapshot_create(const char *filename, uint64_t sequence) {
    if (!filename || filename[0] == '\0') return -1;

    // 1. Export all visible keys into RAM via storage_foreach()
    SnapList list = {0};
    if (storage_foreach(collect_entry_cb, &list) != 0) {
        snap_list_free(&list);
        return -1;
    }

    // 2. Build temporary file path (<filename>.tmp)
    size_t tmp_len = strlen(filename) + 5;
    char *tmp_path = (char *)malloc(tmp_len);
    if (!tmp_path) {
        snap_list_free(&list);
        return -1;
    }
    snprintf(tmp_path, tmp_len, "%s.tmp", filename);

    // 3. Write snapshot to temporary file
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        free(tmp_path);
        snap_list_free(&list);
        return -1;
    }

    int write_err = 0;
    if (fprintf(fp, "%s\nSEQUENCE %" PRIu64 "\nCOUNT %zu\n",
                SNAPSHOT_MAGIC, sequence, list.count) < 0) {
        write_err = 1;
    }

    for (size_t i = 0; !write_err && i < list.count; i++) {
        if (fprintf(fp, "%s %d\n", list.items[i].key, list.items[i].value) < 0) {
            write_err = 1;
        }
    }

    if (fflush(fp) != 0) write_err = 1;
    if (fclose(fp) != 0) write_err = 1;
    snap_list_free(&list);

    if (write_err) {
        remove(tmp_path);
        free(tmp_path);
        return -1;
    }

    // 4. Validate temp file before publishing
    if (snapshot_validate(tmp_path) != 0) {
        remove(tmp_path);
        free(tmp_path);
        return -1;
    }

    // 5. Finalize atomically (Windows requires removing existing destination first)
#ifdef _WIN32
    remove(filename);
#endif
    if (rename(tmp_path, filename) != 0) {
        remove(tmp_path);
        free(tmp_path);
        return -1;
    }

    free(tmp_path);
    return 0;
}

int snapshot_restore(const char *filename) {
    if (!filename) return -1;

    // 1. Refuse incomplete or corrupted snapshots before touching live storage
    if (snapshot_validate(filename) != 0) {
        return -1;
    }

    FILE *fp = fopen(filename, "rb");
    if (!fp) return -1;

    uint64_t seq = 0, expected_count = 0;
    if (parse_snapshot_header(fp, &seq, &expected_count) != 0) {
        fclose(fp);
        return -1;
    }

    // 2. Stage all entries in a clean temporary buffer first
    SnapList staged = {0};
    char line[SNAP_LINE_MAX];
    char key_buf[SNAP_LINE_MAX];

    for (uint64_t i = 0; i < expected_count; i++) {
        int val = 0;
        if (read_line_strict(fp, line, sizeof(line)) != 1 ||
            parse_entry_line(line, key_buf, sizeof(key_buf), &val) != 0 ||
            snap_list_push(&staged, key_buf, val) != 0) {
            fclose(fp);
            snap_list_free(&staged);
            return -1;
        }
    }
    fclose(fp);

    // 3. Replace old storage cleanly (no obsolete keys left behind)
    if (storage_clear() != 0) {
        snap_list_free(&staged);
        return -1;
    }

    for (size_t i = 0; i < staged.count; i++) {
        if (storage_set(staged.items[i].key, staged.items[i].value) != 0) {
            snap_list_free(&staged);
            return -1;
        }
    }

    snap_list_free(&staged);
    return 0;
}