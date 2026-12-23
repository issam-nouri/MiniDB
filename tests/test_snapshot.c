#include "../src/snapshot.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ============================================================================
// STANDALONE MOCK STORAGE (for unit testing without storage.c)
// ============================================================================

typedef struct {
    char key[128];
    int  value;
} MockItem;

static MockItem *mock_db = NULL;
static size_t    mock_count = 0;
static size_t    mock_cap = 0;

int storage_clear(void) {
    mock_count = 0;
    return 0;
}

int storage_set(const char *key, int value) {
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            mock_db[i].value = value; // Overwrite existing key (no duplicates)
            return 0;
        }
    }
    if (mock_count == mock_cap) {
        size_t new_cap = (mock_cap == 0) ? 128 : mock_cap * 2;
        MockItem *grown = (MockItem *)realloc(mock_db, new_cap * sizeof(MockItem));
        if (!grown) return -1;
        mock_db = grown;
        mock_cap = new_cap;
    }
    strncpy(mock_db[mock_count].key, key, sizeof(mock_db[mock_count].key) - 1);
    mock_db[mock_count].key[sizeof(mock_db[mock_count].key) - 1] = '\0';
    mock_db[mock_count].value = value;
    mock_count++;
    return 0;
}

static int storage_get(const char *key, int *out_val) {
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            *out_val = mock_db[i].value;
            return 0;
        }
    }
    return -1;
}

int storage_foreach(int (*visit)(const char *key, int value, void *context), void *context) {
    for (size_t i = 0; i < mock_count; i++) {
        if (visit(mock_db[i].key, mock_db[i].value, context) != 0) {
            return -1;
        }
    }
    return 0;
}

// ============================================================================
// REQUIRED SNAPSHOT TESTS
// ============================================================================

static void test_empty_snapshot(void) {
    const char *file = "test_empty.snap";
    remove(file);
    storage_clear();

    assert(snapshot_create(file, 0) == 0);
    assert(snapshot_validate(file) == 0);

    uint64_t seq = 999;
    assert(snapshot_get_sequence(file, &seq) == 0);
    assert(seq == 0);

    // Put a stale key, restore empty snapshot, confirm stale key is wiped
    storage_set("Stale", 42);
    assert(snapshot_restore(file) == 0);
    assert(mock_count == 0);

    remove(file);
    printf("[PASS] test_empty_snapshot\n");
}

static void test_updates_no_duplicates_and_restore(void) {
    const char *file = "test_updates.snap";
    remove(file);
    storage_clear();

    // Matches the exact example from the spec (seq 5, 3 keys)
    storage_set("Alice", 100);
    storage_set("Bob", 200);
    storage_set("Alice", 500);
    storage_set("Charlie", 300);
    storage_set("Bob", 900);

    assert(snapshot_create(file, 5) == 0);
    assert(snapshot_validate(file) == 0);

    uint64_t seq = 0;
    assert(snapshot_get_sequence(file, &seq) == 0);
    assert(seq == 5);

    // Mutate DB and add an obsolete key before restoring
    storage_clear();
    storage_set("ObsoleteKey", 9999);
    storage_set("Alice", 1);

    assert(snapshot_restore(file) == 0);
    assert(mock_count == 3);

    int val = 0;
    assert(storage_get("Alice", &val) == 0 && val == 500);
    assert(storage_get("Bob", &val) == 0 && val == 900);
    assert(storage_get("Charlie", &val) == 0 && val == 300);
    assert(storage_get("ObsoleteKey", &val) != 0);

    remove(file);
    printf("[PASS] test_updates_no_duplicates_and_restore\n");
}

static void test_10000_keys_snapshot(void) {
    const char *file = "test_10k.snap";
    remove(file);
    storage_clear();

    char key[64];
    for (int i = 0; i < 10000; i++) {
        snprintf(key, sizeof(key), "key_%05d", i);
        assert(storage_set(key, i * 3) == 0);
    }

    assert(snapshot_create(file, 10000) == 0);
    assert(snapshot_validate(file) == 0);

    uint64_t seq = 0;
    assert(snapshot_get_sequence(file, &seq) == 0);
    assert(seq == 10000);

    storage_clear();
    assert(mock_count == 0);
    assert(snapshot_restore(file) == 0);
    assert(mock_count == 10000);

    // Spot-check restored values
    int val = 0;
    assert(storage_get("key_00000", &val) == 0 && val == 0);
    assert(storage_get("key_05432", &val) == 0 && val == 5432 * 3);
    assert(storage_get("key_09999", &val) == 0 && val == 9999 * 3);

    remove(file);
    printf("[PASS] test_10000_keys_snapshot\n");
}

static void test_reject_corrupted_snapshots(void) {
    const char *file = "test_bad.snap";
    storage_clear();
    storage_set("SafeKey", 777);

    // Case 1: Bad magic header
    FILE *fp = fopen(file, "wb");
    fprintf(fp, "WRONG_MAGIC\nSEQUENCE 1\nCOUNT 1\nAlice 10\n");
    fclose(fp);
    assert(snapshot_validate(file) != 0);
    assert(snapshot_restore(file) != 0);

    // Case 2: Truncated file (COUNT says 3, only 1 line present)
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 3\nAlice 10\n");
    fclose(fp);
    assert(snapshot_validate(file) != 0);
    assert(snapshot_restore(file) != 0);

    // Case 3: Malformed value (non-integer)
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 1\nAlice not_a_number\n");
    fclose(fp);
    assert(snapshot_validate(file) != 0);
    assert(snapshot_restore(file) != 0);

    // Case 4: Extra unexpected lines beyond COUNT
    fp = fopen(file, "wb");
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 10\nCOUNT 1\nAlice 10\nBob 20\n");
    fclose(fp);
    assert(snapshot_validate(file) != 0);

    // Verify failed restores never corrupted live storage
    int val = 0;
    assert(mock_count == 1);
    assert(storage_get("SafeKey", &val) == 0 && val == 777);

    remove(file);
    printf("[PASS] test_reject_corrupted_snapshots\n");
}

int main(void) {
    test_empty_snapshot();
    test_updates_no_duplicates_and_restore();
    test_10000_keys_snapshot();
    test_reject_corrupted_snapshots();

    free(mock_db);
    printf("All snapshot tests passed!\n");
    return 0;
}