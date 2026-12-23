#include <stdio.h>
#include <assert.h>

#include "../src/replication.h"
#include "../src/replication_log.h"
#include "../src/storage.h"

int main(void)
{
    int value;

    printf("===== TEST REPLICATION SET =====\n");

    /* Initialisation du B-tree disque */
    assert(storage_init(STORAGE_BTREE) == 1);

    /* Initialisation de la replication */
    assert(replication_init() == 1);

/* Simulation de trois Replicas connectes */

    assert(replication_add_replica(
        1, "192.168.1.11") == 1);

    assert(replication_add_replica(
        2, "192.168.1.12") == 1);

    assert(replication_add_replica(
        3, "192.168.1.13") == 1);    

    printf("Test 1 OK : Initialisation\n");

    /* Insertion */
    assert(replication_set("Alice", 100) == 1);
    assert(replication_set("Bob", 200) == 1);
    assert(replication_set("Charlie", 300) == 1);

    printf("Test 2 OK : Insertion\n");

    /* Verification des valeurs */
    assert(storage_get("Alice", &value) == 1);
    assert(value == 100);

    assert(storage_get("Bob", &value) == 1);
    assert(value == 200);

    assert(storage_get("Charlie", &value) == 1);
    assert(value == 300);

    printf("Test 3 OK : Lecture\n");

    /* Mise a jour */
    assert(replication_set("Alice", 500) == 1);

    assert(storage_get("Alice", &value) == 1);
    assert(value == 500);

    printf("Test 4 OK : Mise a jour\n");

    /* Verification de la sequence */
    assert(replication_log_last_sequence() == 4);

    printf("Test 5 OK : Sequence\n");

    /* Tests des cles invalides */
    assert(replication_set(NULL, 100) == 0);
    assert(replication_set("", 100) == 0);

    assert(replication_log_last_sequence() == 4);

    printf("Test 6 OK : Cles invalides\n");

    replication_status();

    /* Fermeture */
    replication_close();
    storage_close();

    /* Redemarrage */
    assert(storage_init(STORAGE_BTREE) == 1);
    assert(replication_init() == 1);

    assert(replication_log_last_sequence() == 4);

    assert(storage_get("Alice", &value) == 1);
    assert(value == 500);

    printf("Test 7 OK : Persistance\n");

    replication_close();
    storage_close();

    printf("\nALL TESTS PASSED\n");

    return 0;
}