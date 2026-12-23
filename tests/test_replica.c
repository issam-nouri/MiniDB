#include "../src/replica.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * MOCK STORAGE (MiniDB convention: 1 = success, 0 = failure)
 * ========================================================================== */

typedef struct {
    char key[REPLICA_MAX_KEY_LEN + 1];
    int  value;
} MockItem;

static MockItem mock_db[128];
static size_t   mock_count = 0;
static int      mock_fail_next_set = 0;

static void cleanup_state_files(void) {
    remove("replica_1.state");
    remove("replica_2.state");
    remove("replica_3.state");
    remove("replica_1.snap");
    remove("replica_2.snap");
    remove("replica_3.snap");
}

static void mock_reset(void) {
    mock_count = 0;
    mock_fail_next_set = 0;
    cleanup_state_files();
}

int storage_clear(void) {
    mock_count = 0;
    return 1; /* success */
}

int storage_set(const char *key, int value) {
    if (mock_fail_next_set) {
        mock_fail_next_set = 0;
        return 0; /* failure */
    }
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            mock_db[i].value = value;
            return 1; /* success */
        }
    }
    if (mock_count >= 128) return 0;
    strncpy(mock_db[mock_count].key, key, sizeof(mock_db[mock_count].key) - 1);
    mock_db[mock_count].key[sizeof(mock_db[mock_count].key) - 1] = '\0';
    mock_db[mock_count].value = value;
    mock_count++;
    return 1; /* success */
}

int storage_foreach(int (*visit)(const char *key, int value, void *context), void *context) {
    for (size_t i = 0; i < mock_count; i++) {
        if (visit(mock_db[i].key, mock_db[i].value, context) != 1) {
            return 0;
        }
    }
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

/* ============================================================================
 * TESTS
 * ========================================================================== */

static void test_dynamic_replica_ids(void) {
    mock_reset();

    assert(replica_init(0) == REPLICA_ERROR);
    assert(replica_init(-1) == REPLICA_ERROR);

    /* PC2 = Replica 1, PC3 = Replica 2, PC4 = Replica 3 */
    assert(replica_init(1) == REPLICA_OK);
    assert(replica_apply_set(1, "Alice", 100) == REPLICA_OK);
    replica_close();

    assert(replica_init(2) == REPLICA_OK);
    assert(replica_last_sequence() == 0);
    assert(replica_apply_set(1, "Alice", 100) == REPLICA_OK);
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_OK);
    replica_close();

    assert(replica_init(3) == REPLICA_OK);
    assert(replica_last_sequence() == 0);
    replica_close();

    /* Reopen Replica 1 and Replica 2 to confirm separate state files */
    assert(replica_init(1) == REPLICA_OK);
    assert(replica_last_sequence() == 1);
    replica_close();

    assert(replica_init(2) == REPLICA_OK);
    assert(replica_last_sequence() == 2);
    replica_close();

    printf("[PASS] test_dynamic_replica_ids\n");
}

static void test_initial_apply_and_return_convention(void) {
    mock_reset();
    assert(replica_init(1) == REPLICA_OK);
    assert(replica_last_sequence() == 0);

    /* Matches Primary's exact commands */
    assert(replica_handle_command("SET 1 Alice 100\n") == REPLICA_OK);
    assert(replica_handle_command("SET 2 Bob 200\n") == REPLICA_OK);
    assert(replica_handle_command("SET 3 Alice 500\n") == REPLICA_OK);
    assert(replica_last_sequence() == 3);

    int val = 0;
    assert(mock_count == 2);
    assert(mock_get("Alice", &val) == 1 && val == 500);
    assert(mock_get("Bob", &val) == 1 && val == 200);

    replica_close();
    printf("[PASS] test_initial_apply_and_return_convention\n");
}

static void test_duplicates_and_gaps(void) {
    mock_reset();

    FILE *fp = fopen("replica_1.state", "wb");
    assert(fp != NULL);
    fprintf(fp, "100\n");
    fclose(fp);

    assert(replica_init(1) == REPLICA_OK);
    assert(replica_last_sequence() == 100);

    assert(replica_apply_set(99, "Old", 1) == REPLICA_ALREADY_APPLIED);
    assert(mock_count == 0);
    assert(replica_last_sequence() == 100);

    assert(replica_apply_set(100, "Same", 2) == REPLICA_RESEND_ACK);
    assert(mock_count == 0);
    assert(replica_last_sequence() == 100);

    assert(replica_apply_set(105, "Future", 3) == REPLICA_GAP_DETECTED);
    assert(mock_count == 0);
    assert(replica_last_sequence() == 100);

    assert(replica_apply_set(101, "Charlie", 300) == REPLICA_OK);
    assert(replica_last_sequence() == 101);
    int val = 0;
    assert(mock_get("Charlie", &val) == 1 && val == 300);

    replica_close();
    printf("[PASS] test_duplicates_and_gaps\n");
}

static void test_invalid_inputs_and_storage_failure(void) {
    mock_reset();
    assert(replica_init(1) == REPLICA_OK);

    char too_long[REPLICA_MAX_KEY_LEN + 10];
    memset(too_long, 'a', REPLICA_MAX_KEY_LEN + 5);
    too_long[REPLICA_MAX_KEY_LEN + 5] = '\0';

    assert(replica_apply_set(0, "Alice", 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, NULL, 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, "", 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, "Bad Key", 10) == REPLICA_ERROR);
    assert(replica_apply_set(1, too_long, 10) == REPLICA_ERROR);
    assert(replica_last_sequence() == 0);

    assert(replica_apply_set(1, "Alice", 100) == REPLICA_OK);

    /* storage_set returns 0 (failure): sequence must NOT advance */
    mock_fail_next_set = 1;
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_ERROR);
    assert(replica_last_sequence() == 1);

    /* Retry sequence 2 after storage recovers (returns 1) */
    assert(replica_apply_set(2, "Bob", 200) == REPLICA_OK);
    assert(replica_last_sequence() == 2);

    replica_close();
    printf("[PASS] test_invalid_inputs_and_storage_failure\n");
}

static void test_corrupted_state_file(void) {
    mock_reset();

    FILE *fp = fopen("replica_1.state", "wb");
    assert(fp != NULL);
    fprintf(fp, "not_a_sequence\n");
    fclose(fp);
    assert(replica_init(1) == REPLICA_ERROR);

    /* Trailing second line must also be rejected */
    fp = fopen("replica_1.state", "wb");
    assert(fp != NULL);
    fprintf(fp, "10\nextra\n");
    fclose(fp);
    assert(replica_init(1) == REPLICA_ERROR);

    cleanup_state_files();
    printf("[PASS] test_corrupted_state_file\n");
}

int main(void) {
    test_dynamic_replica_ids();
    test_initial_apply_and_return_convention();
    test_duplicates_and_gaps();
    test_invalid_inputs_and_storage_failure();
    test_corrupted_state_file();

    cleanup_state_files();
    printf("All replica tests passed!\n");
    return 0;
}