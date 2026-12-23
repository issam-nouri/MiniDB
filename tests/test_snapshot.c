#include "../src/snapshot.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * MOCK STORAGE (MiniDB convention: 1 = success, 0 = failure)
 * ========================================================================== */

typedef struct {
    char key[512];
    int  value;
} MockItem;

static MockItem *mock_db = NULL;
static size_t    mock_count = 0;
static size_t    mock_cap = 0;
static int       mock_fail_foreach = 0;
static int       mock_fail_set_on_call = 0; /* N > 0: fail on the Nth call */

static void mock_reset_flags(void) {
    mock_fail_foreach = 0;
    mock_fail_set_on_call = 0;
}

int storage_clear(void) {
    mock_count = 0;
    return 1; /* success */
}

int storage_set(const char *key, int value) {
    if (mock_fail_set_on_call > 0) {
        mock_fail_set_on_call--;
        if (mock_fail_set_on_call == 0) {
            return 0; /* failure */
        }
    }
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            mock_db[i].value = value;
            return 1; /* success */
        }
    }
    if (mock_count == mock_cap) {
        size_t new_cap = (mock_cap == 0) ? 128 : mock_cap * 2;
        MockItem *grown = (MockItem *)realloc(mock_db, new_cap * sizeof(MockItem));
        if (!grown) return 0; /* failure */
        mock_db = grown;
        mock_cap = new_cap;
    }
    strncpy(mock_db[mock_count].key, key, sizeof(mock_db[mock_count].key) - 1);
    mock_db[mock_count].key[sizeof(mock_db[mock_count].key) - 1] = '\0';
    mock_db[mock_count].value = value;
    mock_count++;
    return 1; /* success */
}

static int mock_get(const char *key, int *out_val) {
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            *out_val = mock_db[i].value;
            return 1;
        }
    }
    return 0;
}

int storage_foreach(int (*visit)(const char *key, int value, void *context), void *context) {
    if (mock_fail_foreach) {
        return 0; /* failure */
    }
    for (size_t i = 0; i < mock_count; i++) {
        /* visit returns 1 to continue, 0 to stop on error */
        if (visit(mock_db[i].key, mock_db[i].value, context) != 1) {
            return 0;
        }
    }
    return 1; /* success */
}

/* ============================================================================
 * TESTS
 * ========================================================================== */

static void test_empty_snapshot(void) {
    const char *file = "test_empty.snap";
    remove(file);
    mock_reset_flags();
    assert(storage_clear() == 1);

    assert(snapshot_create(file, 0) == 0);
    assert(snapshot_validate(file) == 0);

    uint64_t seq = 999;
    assert(snapshot_get_sequence(file, &seq) == 0);
    assert(seq == 0);

    assert(storage_set("Stale", 42) == 1);
    assert(snapshot_restore(file) == 0);
    assert(mock_count == 0);

    remove(file);
    printf("[PASS] test_empty_snapshot\n");
}

static void test_updates_no_duplicates_and_restore(void) {
    const char *file = "test_updates.snap";
    remove(file);
    mock_reset_flags();
    assert(storage_clear() == 1);

    assert(storage_set("Alice", 100) == 1);
    assert(storage_set("Bob", 200) == 1);
    assert(storage_set("Alice", 500) == 1);
    assert(storage_set("Charlie", 300) == 1);
    assert(storage_set("Bob", 900) == 1);

    assert(snapshot_create(file, 5) == 0);
    assert(snapshot_validate(file) == 0);

    uint64_t seq = 0;
    assert(snapshot_get_sequence(file, &seq) == 0);
    assert(seq == 5);

    assert(storage_clear() == 1);
    assert(storage_set("ObsoleteKey", 9999) == 1);
    assert(storage_set("Alice", 1) == 1);

    assert(snapshot_restore(file) == 0);
    assert(mock_count == 3);

    int val = 0;
    assert(mock_get("Alice", &val) == 1 && val == 500);
    assert(mock_get("Bob", &val) == 1 && val == 900);
    assert(mock_get("Charlie", &val) == 1 && val == 300);
    assert(mock_get("ObsoleteKey", &val) == 0);

    remove(file);
    printf("[PASS] test_updates_no_duplicates_and_restore\n");
}

static void test_10000_keys_snapshot(void) {
    const char *file = "test_10k.snap";
    remove(file);
    mock_reset_flags();
    assert(storage_clear() == 1);

    char key[64];
    for (int i = 0; i < 10000; i++) {
        snprintf(key, sizeof(key), "key_%05d", i);
        assert(storage_set(key, i * 3) == 1);
    }

    assert(snapshot_create(file, 10000) == 0);
    assert(snapshot_validate(file) == 0);

    uint64_t seq = 0;
    assert(snapshot_get_sequence(file, &seq) == 0);
    assert(seq == 10000);

    assert(storage_clear() == 1);
    assert(mock_count == 0);
    assert(snapshot_restore(file) == 0);
    assert(mock_count == 10000);

    int val = 0;
    assert(mock_get("key_00000", &val) == 1 && val == 0);
    assert(mock_get("key_05432", &val) == 1 && val == 5432 * 3);
    assert(mock_get("key_09999", &val) == 1 && val == 9999 * 3);

    remove(file);
    printf("[PASS] test_10000_keys_snapshot\n");
}

static void test_reject_corrupted_and_limits(void) {
    const char *file = "test_bad.snap";
    mock_reset_flags();
    assert(storage_clear() == 1);
    assert(storage_set("SafeKey", 777) == 1);

    /* 1. Wrong magic header */
    FILE *fp = fopen(file, "wb");
    fprintf(fp, "WRONG_MAGIC\nSEQUENCE 1\nCOUNT 1\nAlice 10\n");
    fclose(fp);
    assert(snapshot_validate(file) == -1);
    assert(snapshot_restore(file) == -1);

    /* 2. Truncated file */
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 3\nAlice 10\n");
    fclose(fp);
    assert(snapshot_validate(file) == -1);
    assert(snapshot_restore(file) == -1);

    /* 3. Non-integer value */
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 1\nAlice not_a_number\n");
    fclose(fp);
    assert(snapshot_validate(file) == -1);
    assert(snapshot_restore(file) == -1);

    /* 4. Extra trailing lines */
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 1\nAlice 10\nBob 20\n");
    fclose(fp);
    assert(snapshot_validate(file) == -1);

    /* 5. Duplicate key inside snapshot */
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 2\nAlice 10\nAlice 20\n");
    fclose(fp);
    assert(snapshot_validate(file) == -1);
    assert(snapshot_restore(file) == -1);

    /* 6. Embedded NUL byte */
    fp = fopen(file, "wb");
    fwrite("MINIDB_SNAPSHOT_V1\nSEQUENCE 1\nCOUNT 1\nAli\0ce 10\n", 1, 48, fp);
    fclose(fp);
    assert(snapshot_validate(file) == -1);

    /* 7. Oversized key (> SNAPSHOT_MAX_KEY_LEN) */
    char long_key[SNAPSHOT_MAX_KEY_LEN + 20];
    memset(long_key, 'k', SNAPSHOT_MAX_KEY_LEN + 10);
    long_key[SNAPSHOT_MAX_KEY_LEN + 10] = '\0';
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 1\nCOUNT 1\n%s 10\n", long_key);
    fclose(fp);
    assert(snapshot_validate(file) == -1);

    /* 8. storage_foreach error aborts snapshot_create */
    mock_fail_foreach = 1;
    assert(snapshot_create(file, 99) == -1);
    mock_fail_foreach = 0;

    /* 9. visit callback aborts on oversized key */
    assert(storage_set(long_key, 123) == 1);
    assert(snapshot_create(file, 99) == -1);
    assert(storage_clear() == 1);
    assert(storage_set("SafeKey", 777) == 1);

    /* Live storage must remain untouched */
    int val = 0;
    assert(mock_count == 1);
    assert(mock_get("SafeKey", &val) == 1 && val == 777);

    remove(file);
    printf("[PASS] test_reject_corrupted_and_limits\n");
}

static void test_restore_rollback_on_storage_failure(void) {
    const char *file = "test_rollback.snap";
    remove(file);
    mock_reset_flags();

    /* Build snapshot with 3 entries */
    assert(storage_clear() == 1);
    assert(storage_set("NewA", 1) == 1);
    assert(storage_set("NewB", 2) == 1);
    assert(storage_set("NewC", 3) == 1);
    assert(snapshot_create(file, 10) == 0);

    /* Restore prior live DB */
    assert(storage_clear() == 1);
    assert(storage_set("SafeKey", 777) == 1);
    assert(storage_set("KeepMe", 888) == 1);

    /* Fail on the 2nd storage_set() during restore */
    mock_fail_set_on_call = 2;
    assert(snapshot_restore(file) == -1);

    /* Rollback must preserve original keys intact */
    int val = 0;
    assert(mock_count == 2);
    assert(mock_get("SafeKey", &val) == 1 && val == 777);
    assert(mock_get("KeepMe", &val) == 1 && val == 888);
    assert(mock_get("NewA", &val) == 0);

    remove(file);
    printf("[PASS] test_restore_rollback_on_storage_failure\n");
}

int main(void) {
    test_empty_snapshot();
    test_updates_no_duplicates_and_restore();
    test_10000_keys_snapshot();
    test_reject_corrupted_and_limits();
    test_restore_rollback_on_storage_failure();

    free(mock_db);
    printf("All snapshot tests passed!\n");
    return 0;
}