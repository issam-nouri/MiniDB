#include <stdio.h>
#include <assert.h>

#include "../src/replication.h"
#include "../src/replication_log.h"
#include "../src/storage.h"

int main(void)
{
    printf("===== TEST QUORUM =====\n");

    /* Initialisation */
    assert(storage_init(STORAGE_BTREE) == 1);
    assert(replication_init() == 1);

    /* Connexion des trois Replicas */
    assert(replication_add_replica(
        1, "192.168.1.11") == 1);

    assert(replication_add_replica(
        2, "192.168.1.12") == 1);

    assert(replication_add_replica(
        3, "192.168.1.13") == 1);

    /* Insertion locale et broadcast simule */
    assert(replication_set("Alice", 100) == 1);

    uint64_t sequence =
        replication_log_last_sequence();

    /* Test 1 : Aucun ACK */
    printf("\n--- TEST 1 : 0 ACK ---\n");

    assert(replication_wait_ack(sequence) == 0);

    /* Test 2 : Un seul ACK */
    printf("\n--- TEST 2 : 1 ACK ---\n");

    assert(replication_update_sequence(
        1, sequence) == 1);

    assert(replication_wait_ack(sequence) == 0);

    /* Test 3 : Deux ACK */
    printf("\n--- TEST 3 : 2 ACK ---\n");

    assert(replication_update_sequence(
        2, sequence) == 1);

    assert(replication_wait_ack(sequence) == 1);

    /* Test 4 : Trois ACK */
    printf("\n--- TEST 4 : 3 ACK ---\n");

    assert(replication_update_sequence(
        3, sequence) == 1);

    assert(replication_wait_ack(sequence) == 1);

    /* Test 5 : Nouvelle operation */
    printf("\n--- TEST 5 : NOUVELLE SEQUENCE ---\n");

    assert(replication_set("Bob", 200) == 1);

    sequence = replication_log_last_sequence();

    /* Les anciens ACK ne doivent pas suffire */
    assert(replication_wait_ack(sequence) == 0);

    /* Test 6 : Un Replica deconnecte */
    printf("\n--- TEST 6 : PANNE REPLICA 3 ---\n");

    assert(replication_remove_replica(3) == 1);

    assert(replication_update_sequence(
        1, sequence) == 1);

    assert(replication_update_sequence(
        2, sequence) == 1);

    assert(replication_wait_ack(sequence) == 1);

    replication_status();

    /* Fermeture */
    replication_close();
    storage_close();

    printf("\nALL QUORUM TESTS PASSED\n");

    return 0;
}