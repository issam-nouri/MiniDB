#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "snapshot.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define SNAP_LINE_MAX 512

/*
 * Storage engine hooks (provided by Issam's storage.c, mocked in unit tests).
 * MiniDB storage convention:
 *   - storage_set / storage_clear / storage_foreach : 1 = success, 0 = failure
 *   - visit callback                                : 1 = continue, 0 = stop on error
 */
extern int storage_foreach(
    int (*visit)(const char *key, int value, void *context),
    void *context
);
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

/* Small open-addressing hash set for O(n) duplicate-key detection */
typedef struct {
    char **keys;
    size_t cap;
    size_t count;
} KeySet;

/* ============================================================================
 * INTERNAL HELPERS
 * ========================================================================== */

static int sync_file(FILE *fp) {
    if (fflush(fp) != 0) return -1;
#ifdef _WIN32
    if (_commit(_fileno(fp)) != 0) return -1;
#else
    if (fsync(fileno(fp)) != 0) return -1;
#endif
    return 0;
}

static bool is_valid_key_strict(const char *key, size_t len) {
    if (!key || len == 0 || len > SNAPSHOT_MAX_KEY_LEN) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)key[i];
        if (c <= 32 || c == 127) { /* Reject whitespace, NUL, and control chars */
            return false;
        }
    }
    return true;
}

static char *dup_string(const char *s, size_t len) {
    char *copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

static uint64_t fnv1a_hash(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
        h ^= (uint64_t)(*p);
        h *= 1099511628211ULL;
    }
    return h;
}

static void keyset_free(KeySet *set) {
    if (!set || !set->keys) return;
    for (size_t i = 0; i < set->cap; i++) {
        free(set->keys[i]);
    }
    free(set->keys);
    set->keys = NULL;
    set->cap = 0;
    set->count = 0;
}

static int keyset_init(KeySet *set, size_t initial_cap) {
    size_t cap = 64;
    while (cap < initial_cap) {
        if (cap > SIZE_MAX / 2) return -1;
        cap *= 2;
    }
    set->keys = (char **)calloc(cap, sizeof(char *));
    if (!set->keys) return -1;
    set->cap = cap;
    set->count = 0;
    return 0;
}

static int keyset_grow(KeySet *set) {
    if (set->cap > SIZE_MAX / 2) return -1;
    size_t new_cap = set->cap * 2;
    char **new_keys = (char **)calloc(new_cap, sizeof(char *));
    if (!new_keys) return -1;

    for (size_t i = 0; i < set->cap; i++) {
        if (set->keys[i]) {
            size_t idx = (size_t)(fnv1a_hash(set->keys[i]) & (new_cap - 1));
            while (new_keys[idx]) {
                idx = (idx + 1) & (new_cap - 1);
            }
            new_keys[idx] = set->keys[i];
        }
    }
    free(set->keys);
    set->keys = new_keys;
    set->cap = new_cap;
    return 0;
}

/* Returns: 1 = inserted, 0 = duplicate key, -1 = OOM */
static int keyset_insert(KeySet *set, const char *key, size_t len) {
    if (set->cap == 0 && keyset_init(set, 64) != 0) {
        return -1;
    }
    if ((set->count + 1) * 10 >= set->cap * 7) {
        if (keyset_grow(set) != 0) return -1;
    }

    size_t idx = (size_t)(fnv1a_hash(key) & (set->cap - 1));
    while (set->keys[idx]) {
        if (strcmp(set->keys[idx], key) == 0) {
            return 0; /* Duplicate */
        }
        idx = (idx + 1) & (set->cap - 1);
    }

    char *copy = dup_string(key, len);
    if (!copy) return -1;
    set->keys[idx] = copy;
    set->count++;
    return 1;
}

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
    if (!key) return -1;
    size_t len = strlen(key);
    if (!is_valid_key_strict(key, len)) return -1;
    if ((uint64_t)list->count >= SNAPSHOT_MAX_ENTRIES) return -1;

    if (list->count == list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 64 : list->capacity * 2;
        if (new_cap < list->capacity || new_cap > SIZE_MAX / sizeof(SnapEntry)) {
            return -1;
        }
        SnapEntry *grown = (SnapEntry *)realloc(list->items, new_cap * sizeof(SnapEntry));
        if (!grown) return -1;
        list->items = grown;
        list->capacity = new_cap;
    }

    char *copy = dup_string(key, len);
    if (!copy) return -1;

    list->items[list->count].key = copy;
    list->items[list->count].value = value;
    list->count++;
    return 0;
}

/* Callback for storage_foreach(): 1 = continue, 0 = stop on error */
static int collect_entry_cb(const char *key, int value, void *context) {
    SnapList *list = (SnapList *)context;
    if (snap_list_push(list, key, value) != 0) {
        return 0;
    }
    return 1;
}

/*
 * Reads one line ending in '\n' or EOF.
 * Accepts LF (Ubuntu) and CRLF (Windows); rejects embedded NUL, bare CR,
 * oversized lines, and files exceeding SNAPSHOT_MAX_FILE_BYTES.
 * Returns: 1 = line read, 0 = clean EOF, -1 = error/corrupt.
 */
static int read_line_strict(FILE *fp, char *buf, size_t size, uint64_t *bytes_read) {
    size_t pos = 0;
    int ch;

    while ((ch = fgetc(fp)) != EOF) {
        if (bytes_read) {
            (*bytes_read)++;
            if (*bytes_read > SNAPSHOT_MAX_FILE_BYTES) {
                return -1;
            }
        }
        if (ch == '\0') {
            return -1;
        }
        if (ch == '\n') {
            if (pos > 0 && buf[pos - 1] == '\r') {
                pos--;
            }
            buf[pos] = '\0';
            return 1;
        }
        if (pos > 0 && buf[pos - 1] == '\r') {
            return -1;
        }
        if (pos + 1 >= size) {
            return -1;
        }
        buf[pos++] = (char)ch;
    }

    if (ferror(fp)) return -1;
    if (pos == 0) return 0;
    if (buf[pos - 1] == '\r') return -1;

    buf[pos] = '\0';
    return 1;
}

static bool parse_u64_strict(const char *str, uint64_t *out) {
    if (!str || !isdigit((unsigned char)str[0])) return false;
    errno = 0;
    char *end = NULL;
    unsigned long long val = strtoull(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0') return false;
    *out = (uint64_t)val;
    return true;
}

static bool parse_int_strict(const char *str, int *out) {
    if (!str || str[0] == '\0') return false;
    if (str[0] == '-') {
        if (!isdigit((unsigned char)str[1])) return false;
    } else if (!isdigit((unsigned char)str[0])) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    long val = strtol(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0') return false;
    if (val < INT_MIN || val > INT_MAX) return false;
    *out = (int)val;
    return true;
}

static int parse_snapshot_header(FILE *fp, uint64_t *seq_out, uint64_t *count_out,
                                 uint64_t *bytes_read) {
    char line[SNAP_LINE_MAX];

    if (read_line_strict(fp, line, sizeof(line), bytes_read) != 1) return -1;
    if (strcmp(line, SNAPSHOT_MAGIC) != 0) return -1;

    if (read_line_strict(fp, line, sizeof(line), bytes_read) != 1) return -1;
    if (strncmp(line, "SEQUENCE ", 9) != 0) return -1;
    if (!parse_u64_strict(line + 9, seq_out)) return -1;

    if (read_line_strict(fp, line, sizeof(line), bytes_read) != 1) return -1;
    if (strncmp(line, "COUNT ", 6) != 0) return -1;
    if (!parse_u64_strict(line + 6, count_out)) return -1;
    if (*count_out > SNAPSHOT_MAX_ENTRIES) return -1;

    return 0;
}

static int parse_entry_line(const char *line, char *key_out, size_t key_cap,
                            size_t *key_len_out, int *val_out) {
    const char *space = strchr(line, ' ');
    if (!space || space == line) return -1;

    size_t key_len = (size_t)(space - line);
    if (key_len >= key_cap || !is_valid_key_strict(line, key_len)) {
        return -1;
    }

    memcpy(key_out, line, key_len);
    key_out[key_len] = '\0';

    if (!parse_int_strict(space + 1, val_out)) return -1;
    if (key_len_out) *key_len_out = key_len;
    return 0;
}

/* ============================================================================
 * PUBLIC SNAPSHOT API (0 = success, -1 = error)
 * ========================================================================== */

int snapshot_get_sequence(const char *filename, uint64_t *sequence) {
    if (!filename || filename[0] == '\0' || !sequence) return -1;

    FILE *fp = fopen(filename, "rb");
    if (!fp) return -1;

    uint64_t seq = 0, count = 0, bytes_read = 0;
    int status = parse_snapshot_header(fp, &seq, &count, &bytes_read);
    fclose(fp);

    if (status != 0) return -1;
    *sequence = seq;
    return 0;
}

int snapshot_validate(const char *filename) {
    if (!filename || filename[0] == '\0') return -1;

    FILE *fp = fopen(filename, "rb");
    if (!fp) return -1;

    uint64_t seq = 0, expected_count = 0, bytes_read = 0;
    if (parse_snapshot_header(fp, &seq, &expected_count, &bytes_read) != 0) {
        fclose(fp);
        return -1;
    }

    char line[SNAP_LINE_MAX];
    char key_buf[SNAP_LINE_MAX];
    KeySet seen = {0};
    uint64_t actual_count = 0;

    while (true) {
        int r = read_line_strict(fp, line, sizeof(line), &bytes_read);
        if (r == 0) break;
        if (r < 0) {
            keyset_free(&seen);
            fclose(fp);
            return -1;
        }

        size_t key_len = 0;
        int val = 0;
        if (parse_entry_line(line, key_buf, sizeof(key_buf), &key_len, &val) != 0) {
            keyset_free(&seen);
            fclose(fp);
            return -1;
        }

        actual_count++;
        if (actual_count > expected_count) {
            keyset_free(&seen);
            fclose(fp);
            return -1;
        }

        if (keyset_insert(&seen, key_buf, key_len) != 1) {
            keyset_free(&seen);
            fclose(fp);
            return -1; /* Duplicate key or OOM */
        }
    }

    bool read_err = (ferror(fp) != 0);
    keyset_free(&seen);
    fclose(fp);

    if (read_err || actual_count != expected_count) {
        return -1;
    }
    return 0;
}

int snapshot_create(const char *filename, uint64_t sequence) {
    if (!filename || filename[0] == '\0') return -1;

    /* 1. Export all visible keys via storage_foreach() (1 = success, 0 = failure) */
    SnapList list = {0};
    if (storage_foreach(collect_entry_cb, &list) != 1) {
        snap_list_free(&list);
        return -1;
    }

    /* 2. Build temporary path "<filename>.tmp" */
    size_t tmp_len = strlen(filename) + 5;
    char *tmp_path = (char *)malloc(tmp_len);
    if (!tmp_path) {
        snap_list_free(&list);
        return -1;
    }
    snprintf(tmp_path, tmp_len, "%s.tmp", filename);

    /* 3. Write snapshot to temporary file */
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        free(tmp_path);
        snap_list_free(&list);
        return -1;
    }

    int write_err = 0;
    if (fprintf(fp, "%s\nSEQUENCE %" PRIu64 "\nCOUNT %" PRIu64 "\n",
                SNAPSHOT_MAGIC, sequence, (uint64_t)list.count) < 0) {
        write_err = 1;
    }

    for (size_t i = 0; !write_err && i < list.count; i++) {
        if (fprintf(fp, "%s %d\n", list.items[i].key, list.items[i].value) < 0) {
            write_err = 1;
        }
    }

    if (!write_err && sync_file(fp) != 0) write_err = 1;
    if (fclose(fp) != 0) write_err = 1;
    snap_list_free(&list);

    if (write_err) {
        remove(tmp_path);
        free(tmp_path);
        return -1;
    }

    /* 4. Validate temporary file before publishing (also catches duplicate keys) */
    if (snapshot_validate(tmp_path) != 0) {
        remove(tmp_path);
        free(tmp_path);
        return -1;
    }

    /* 5. Atomic publish (Windows requires removing destination before rename) */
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
    if (!filename || filename[0] == '\0') return -1;

    /* 1. Validate snapshot completely before touching live storage */
    if (snapshot_validate(filename) != 0) {
        return -1;
    }

    FILE *fp = fopen(filename, "rb");
    if (!fp) return -1;

    uint64_t seq = 0, expected_count = 0, bytes_read = 0;
    if (parse_snapshot_header(fp, &seq, &expected_count, &bytes_read) != 0) {
        fclose(fp);
        return -1;
    }

    /* 2. Stage all snapshot entries in RAM */
    SnapList staged = {0};
    char line[SNAP_LINE_MAX];
    char key_buf[SNAP_LINE_MAX];

    for (uint64_t i = 0; i < expected_count; i++) {
        size_t key_len = 0;
        int val = 0;
        if (read_line_strict(fp, line, sizeof(line), &bytes_read) != 1 ||
            parse_entry_line(line, key_buf, sizeof(key_buf), &key_len, &val) != 0 ||
            snap_list_push(&staged, key_buf, val) != 0) {
            fclose(fp);
            snap_list_free(&staged);
            return -1;
        }
    }
    fclose(fp);

    /* 3. Back up current storage so a mid-restore failure can roll back */
    SnapList backup = {0};
    if (storage_foreach(collect_entry_cb, &backup) != 1) {
        snap_list_free(&backup);
        snap_list_free(&staged);
        return -1;
    }

    /*
     * 4. Replace live storage cleanly (1 = success, 0 = failure).
     * When Issam provides a temporary-storage swap API later, swap into it here
     * instead of clearing live storage in place.
     */
    if (storage_clear() != 1) {
        snap_list_free(&backup);
        snap_list_free(&staged);
        return -1;
    }

    for (size_t i = 0; i < staged.count; i++) {
        if (storage_set(staged.items[i].key, staged.items[i].value) != 1) {
            if (storage_clear() == 1) {
                for (size_t j = 0; j < backup.count; j++) {
                    (void)storage_set(backup.items[j].key, backup.items[j].value);
                }
            }
            snap_list_free(&backup);
            snap_list_free(&staged);
            return -1;
        }
    }

    snap_list_free(&backup);
    snap_list_free(&staged);
    return 0;
}