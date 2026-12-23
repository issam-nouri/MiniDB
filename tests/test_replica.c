#include "../src/replica.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_STATE_FILE "replica.state"

// ============================================================================
// STANDALONE MOCK STORAGE
// ============================================================================

typedef struct {
    char key[128];
    int  value;
} MockItem;

static MockItem mock_db[128];
static size_t   mock_count = 0;
static int      mock_fail_next = 0;

static void mock_reset(void) {
    mock_count = 0;
    mock_fail_next = 0;
    remove(TEST_STATE_FILE);
}

int storage_set(const char *key, int value) {
    if (mock_fail_next) {
        mock_fail_next = 0;
        return -1;
    }
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            mock_db[i].value = value;
            return 0;
        }
    }
    assert(mock_count < 128);
    strncpy(mock_db[mock_count].key, key, sizeof(mock_db[mock_count].key) - 1);
    mock_db[mock_count].key[sizeof(mock_db[mock_count].key) - 1] = '\0';
    mock_db[mock_count].value = value;
    mock_count++;
    return 0;
}

static int mock_get(const char *key, int *out_val) {
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            *out_val = mock_db[i].value;
            return 0;
        }
    }
    return -1;
}

// ============================================================================
// TESTS
// ============================================================================

static void test_initial_apply_and_update(void) {
    mock_reset();
    assert(replica_init() == REPLICA_OK);
    assert(replica_last_sequence() == 0);

    assert(replica_apply_set(1, "Alice", 100) == REPLICA_OK);
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_OK);
    assert(replica_apply_set(3, "Alice", 500) == REPLICA_OK);
    assert(replica_last_sequence() == 3);

    int val = 0;
    assert(mock_count == 2);
    assert(mock_get("Alice", &val) == 0 && val == 500);
    assert(mock_get("Bob", &val) == 0 && val == 200);

    replica_close();
    printf("[PASS] test_initial_apply_and_update\n");
}

static void test_duplicates_and_gaps(void) {
    mock_reset();

    // Seed state at sequence 100 (matches spec example)
    FILE *fp = fopen(TEST_STATE_FILE, "wb");
    assert(fp != NULL);
    fprintf(fp, "100\n");
    fclose(fp);

    assert(replica_init() == REPLICA_OK);
    assert(replica_last_sequence() == 100);

    // 99 -> ignore, do not re-execute
    assert(replica_apply_set(99, "Old", 1) == REPLICA_ALREADY_APPLIED);
    assert(mock_count == 0);
    assert(replica_last_sequence() == 100);

    // 100 -> do not re-execute, signal re-send ACK
    assert(replica_apply_set(100, "Same", 2) == REPLICA_RESEND_ACK);
    assert(mock_count == 0);
    assert(replica_last_sequence() == 100);

    // 105 -> gap detected, do not apply
    assert(replica_apply_set(105, "Future", 3) == REPLICA_GAP_DETECTED);
    assert(mock_count == 0);
    assert(replica_last_sequence() == 100);

    // 101 -> applied normally
    assert(replica_apply_set(101, "Charlie", 300) == REPLICA_OK);
    assert(replica_last_sequence() == 101);
    int val = 0;
    assert(mock_get("Charlie", &val) == 0 && val == 300);

    replica_close();
    printf("[PASS] test_duplicates_and_gaps\n");
}

static void test_persistence_across_restart(void) {
    mock_reset();
    assert(replica_init() == REPLICA_OK);
    assert(replica_apply_set(1, "Alice", 100) == REPLICA_OK);
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_OK);
    replica_close();

    // Restart replica from saved state file
    assert(replica_init() == REPLICA_OK);
    assert(replica_last_sequence() == 2);
    assert(replica_apply_set(1, "Alice", 999) == REPLICA_ALREADY_APPLIED);
    assert(replica_apply_set(4, "David", 400) == REPLICA_GAP_DETECTED);
    assert(replica_apply_set(3, "Charlie", 300) == REPLICA_OK);
    assert(replica_last_sequence() == 3);

    replica_close();
    printf("[PASS] test_persistence_across_restart\n");
}

static void test_invalid_inputs_and_storage_failure(void) {
    mock_reset();
    assert(replica_init() == REPLICA_OK);

    assert(replica_apply_set(0, "Alice", 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, NULL, 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, "", 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, "Bad Key", 10) == REPLICA_ERROR);
    assert(replica_last_sequence() == 0);

    assert(replica_apply_set(1, "Alice", 100) == REPLICA_OK);

    // Simulate storage failure on sequence 2: sequence must NOT advance
    mock_fail_next = 1;
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_ERROR);
    assert(replica_last_sequence() == 1);

    // Retry sequence 2 after storage recovers
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_OK);
    assert(replica_last_sequence() == 2);

    replica_close();
    printf("[PASS] test_invalid_inputs_and_storage_failure\n");
}

static void test_corrupted_state_file(void) {
    mock_reset();
    FILE *fp = fopen(TEST_STATE_FILE, "wb");
    assert(fp != NULL);
    fprintf(fp, "not_a_sequence\n");
    fclose(fp);

    assert(replica_init() == REPLICA_ERROR);
    remove(TEST_STATE_FILE);
    printf("[PASS] test_corrupted_state_file\n");
}

int main(void) {
    test_initial_apply_and_update();
    test_duplicates_and_gaps();
    test_persistence_across_restart();
    test_invalid_inputs_and_storage_failure();
    test_corrupted_state_file();

    remove(TEST_STATE_FILE);
    printf("All replica tests passed!\n");
    return 0;
}