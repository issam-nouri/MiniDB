#include <stdio.h>
#include <assert.h>

#include "../src/replication.h"
#include "../src/replication_log.h"
#include "../src/storage.h"

int main(void)
{
    printf("===== TEST SYNCHRONIZATION =====\n");

    /* Initialisation */
    assert(storage_init(STORAGE_BTREE) == 1);
    assert(replication_init() == 1);

    /* Creation de cinq operations */
    assert(replication_set("Alice", 100));
    assert(replication_set("Bob", 200));
    assert(replication_set("Charlie", 300));
    assert(replication_set("David", 400));
    assert(replication_set("Alice", 500));

    assert(replication_log_last_sequence() == 5);

    /* Connexion des Replicas */
    assert(replication_add_replica(
        1, "192.168.1.11"));

    assert(replication_add_replica(
        2, "192.168.1.12"));

    assert(replication_add_replica(
        3, "192.168.1.13"));

    /* Simulation de leurs dernieres sequences */
    assert(replication_update_sequence(1, 5));
    assert(replication_update_sequence(2, 3));
    assert(replication_update_sequence(3, 2));

    printf("\n===== BEFORE SYNC =====\n");

    replication_status();

    /* Test 1 : Replica deja synchronise */
    assert(replication_sync(1) == 1);

    /* Test 2 : Deux operations manquantes */
    assert(replication_sync(2) == 1);

    /* Simulation ACK */
    assert(replication_update_sequence(2, 5));

    /* Test 3 : Trois operations manquantes */
    assert(replication_sync(3) == 1);

    /* Simulation ACK */
    assert(replication_update_sequence(3, 5));

    /* Test 4 : Replica inexistant */
    assert(replication_sync(99) == 0);

    printf("\n===== AFTER SYNC =====\n");

    replication_status();

    /* Test 5 : Verification du quorum */
    assert(replication_wait_ack(5) == 1);

    /* Fermeture */
    replication_close();
    storage_close();

    printf("\nALL SYNC TESTS PASSED\n");

    return 0;
}