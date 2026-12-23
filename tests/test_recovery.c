#include "../src/replica.h"
#include "../src/snapshot.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_STATE_FILE "replica.state"

// ============================================================================
// STANDALONE MOCK STORAGE (supports snapshot + replica hooks)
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
            mock_db[i].value = value;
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

static int mock_get(const char *key, int *out_val) {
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

static void reset_env(void) {
    storage_clear();
    remove(TEST_STATE_FILE);
}

// ============================================================================
// RECOVERY & RESYNCHRONIZATION TESTS
// ============================================================================

// Exact scenario from page 15 of the spec:
// Snapshot at seq 9000 + replay ops 9001..10000
static void test_snapshot_9000_then_replay_to_10000(void) {
    const char *snap_file = "test_primary_9000.snap";
    remove(snap_file);
    reset_env();

    // 1. Primary builds state up to sequence 9000 and takes a snapshot
    char key[64];
    for (int i = 1; i <= 9000; i++) {
        snprintf(key, sizeof(key), "key_%05d", i);
        assert(storage_set(key, i) == 0);
    }
    assert(snapshot_create(snap_file, 9000) == 0);

    // 2. New Replica starts empty at sequence 0 with an obsolete local entry
    reset_env();
    assert(storage_set("stale_key", 999) == 0);
    assert(replica_init() == REPLICA_OK);
    assert(replica_last_sequence() == 0);

    // 3. Replica restores snapshot at sequence 9000
    assert(replica_restore_snapshot(snap_file) == REPLICA_OK);
    assert(replica_last_sequence() == 9000);
    assert(mock_count == 9000);

    int val = 0;
    assert(mock_get("stale_key", &val) != 0);
    assert(mock_get("key_00001", &val) == 0 && val == 1);
    assert(mock_get("key_09000", &val) == 0 && val == 9000);

    // 4. Primary replays operations 9001..10000 (including updates to older keys)
    char cmd[128];
    for (int seq = 9001; seq <= 10000; seq++) {
        if (seq == 9500) {
            snprintf(cmd, sizeof(cmd), "SET %d key_00001 77777\n", seq);
        } else {
            snprintf(cmd, sizeof(cmd), "SET %d key_%05d %d\n", seq, seq, seq * 2);
        }
        assert(replica_handle_command(cmd) == REPLICA_OK);
    }

    assert(replica_last_sequence() == 10000);
    assert(mock_count == 9999); // key_09500 was skipped because seq 9500 updated key_00001
    assert(mock_get("key_00001", &val) == 0 && val == 77777);
    assert(mock_get("key_09001", &val) == 0 && val == 9001 * 2);
    assert(mock_get("key_10000", &val) == 0 && val == 10000 * 2);

    // 5. Restart Replica and confirm sequence persisted at 10000
    replica_close();
    assert(replica_init() == REPLICA_OK);
    assert(replica_last_sequence() == 10000);
    assert(replica_handle_command("SET 10000 key_10000 1\n") == REPLICA_RESEND_ACK);
    assert(mock_get("key_10000", &val) == 0 && val == 10000 * 2); // Not overwritten

    replica_close();
    remove(snap_file);
    printf("[PASS] test_snapshot_9000_then_replay_to_10000\n");
}

static void test_disconnect_catchup_and_duplicates(void) {
    reset_env();
    assert(replica_init() == REPLICA_OK);

    // Apply ops 1..5 before disconnect
    assert(replica_handle_command("SET 1 Alice 100\n") == REPLICA_OK);
    assert(replica_handle_command("SET 2 Bob 200\n") == REPLICA_OK);
    assert(replica_handle_command("SET 3 Charlie 300\n") == REPLICA_OK);
    assert(replica_handle_command("SET 4 David 400\n") == REPLICA_OK);
    assert(replica_handle_command("SET 5 Eve 500\n") == REPLICA_OK);
    replica_close();

    // Restart after outage (Primary is now at seq 8)
    assert(replica_init() == REPLICA_OK);
    assert(replica_last_sequence() == 5);

    // Out-of-order / gap / duplicate checks on reconnect
    assert(replica_handle_command("SET 8 Frank 800\n") == REPLICA_GAP_DETECTED);
    assert(replica_handle_command("SET 3 Charlie 999\n") == REPLICA_ALREADY_APPLIED);
    assert(replica_handle_command("SET 5 Eve 999\n") == REPLICA_RESEND_ACK);
    assert(replica_last_sequence() == 5);

    // Catch up missing ops 6..8
    assert(replica_handle_command("SET 6 Alice 600\n") == REPLICA_OK);
    assert(replica_handle_command("SET 7 Grace 700\n") == REPLICA_OK);
    assert(replica_handle_command("SET 8 Frank 800\n") == REPLICA_OK);
    assert(replica_last_sequence() == 8);

    int val = 0;
    assert(mock_get("Alice", &val) == 0 && val == 600);
    assert(mock_get("Charlie", &val) == 0 && val == 300);
    assert(mock_get("Eve", &val) == 0 && val == 500);
    assert(mock_get("Frank", &val) == 0 && val == 800);

    replica_close();
    printf("[PASS] test_disconnect_catchup_and_duplicates\n");
}

static void test_corrupt_snapshot_preserves_replica_state(void) {
    const char *bad_snap = "test_bad_recovery.snap";
    reset_env();
    assert(replica_init() == REPLICA_OK);
    assert(replica_handle_command("SET 1 Alice 500\n") == REPLICA_OK);
    assert(replica_handle_command("SET 2 Bob 900\n") == REPLICA_OK);

    // Write truncated snapshot claiming sequence 9000
    FILE *fp = fopen(bad_snap, "wb");
    assert(fp != NULL);
    fprintf(fp, "MINIDB_SNAPSHOT_V1\nSEQUENCE 9000\nCOUNT 3\nAlice 1\n");
    fclose(fp);

    assert(replica_restore_snapshot(bad_snap) == REPLICA_ERROR);
    assert(replica_last_sequence() == 2);

    int val = 0;
    assert(mock_count == 2);
    assert(mock_get("Alice", &val) == 0 && val == 500);
    assert(mock_get("Bob", &val) == 0 && val == 900);

    replica_close();
    remove(bad_snap);
    printf("[PASS] test_corrupt_snapshot_preserves_replica_state\n");
}

static void test_protocol_command_parsing(void) {
    reset_env();
    assert(replica_init() == REPLICA_OK);

    assert(replica_handle_command("PING\n") == REPLICA_OK);
    assert(replica_handle_command("SET 1 Alice -42\r\n") == REPLICA_OK);
    assert(replica_last_sequence() == 1);

    int val = 0;
    assert(mock_get("Alice", &val) == 0 && val == -42);

    // Malformed commands must all fail without advancing sequence
    assert(replica_handle_command("") == REPLICA_ERROR);
    assert(replica_handle_command("UNKNOWN 1\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET 2 Alice\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET 2 Alice 10 extra\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET 2  Alice 10\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET -2 Alice 10\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET 2 Alice not_int\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET 2 Alice +10\n") == REPLICA_ERROR);
    assert(replica_handle_command("SET 2 Alice 10 \n") == REPLICA_ERROR);
    assert(replica_last_sequence() == 1);

    replica_close();
    printf("[PASS] test_protocol_command_parsing\n");
}

int main(void) {
    test_snapshot_9000_then_replay_to_10000();
    test_disconnect_catchup_and_duplicates();
    test_corrupt_snapshot_preserves_replica_state();
    test_protocol_command_parsing();

    free(mock_db);
    remove(TEST_STATE_FILE);
    printf("All recovery tests passed!\n");
    return 0;
}