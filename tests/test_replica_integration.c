#include "../src/replica.h"
#include "../src/snapshot.h"
#include "../src/storage.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

/*
 * Temporary link stubs until Issam adds storage_foreach() and storage_clear()
 * to storage.c. Once implemented in storage.c, compile with:
 *   -DSTORAGE_HAS_SNAPSHOT_HOOKS
 */
#ifndef STORAGE_HAS_SNAPSHOT_HOOKS
int storage_foreach(int (*visit)(const char *key, int value, void *context), void *context) {
    (void)visit;
    (void)context;
    return 0; /* Not yet implemented in real storage.c */
}

int storage_clear(void) {
    return 0; /* Not yet implemented in real storage.c */
}
#endif

int main(void) {
    remove("replica_1.state");
    remove("replica_1.snap");

    /* TODO: Match exact init/open signature in Issam's src/storage.h */
    storage_init(STORAGE_BTREE);

    assert(replica_init(1) == REPLICA_OK);

    /* Reproduces Issam's exact integration test case */
    int rc = replica_apply_set(1, "Alice", 500);
    int stored = 0;

    /* TODO: Match exact storage_get signature in Issam's src/storage.h */
    int found = storage_get("Alice", &stored);

    printf("Valeur enregistree : %d\n", found ? stored : -1);
    printf("Retour replica_apply_set : %d\n", rc);
    printf("Derniere sequence : %llu\n", (unsigned long long)replica_last_sequence());

    assert(found == 1 && stored == 500);
    assert(rc == REPLICA_OK);              /* 0 (was -1 before fix) */
    assert(replica_last_sequence() == 1);  /* 1 (was 0 before fix) */

    /* Verify idempotency & gap detection against real storage */
    assert(replica_apply_set(1, "Alice", 999) == REPLICA_RESEND_ACK);
    assert(replica_apply_set(5, "Future", 1) == REPLICA_GAP_DETECTED);
    assert(replica_handle_command("SET 2 Bob 200\n") == REPLICA_OK);
    assert(replica_last_sequence() == 2);

    replica_close();

    /* TODO: Match exact close signature in Issam's src/storage.h */
    storage_close();

    remove("replica_1.state");
    printf("[PASS] Real disk B-Tree integration test passed!\n");
    return 0;
}