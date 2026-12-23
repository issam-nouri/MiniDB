#include <stdio.h>
#include <assert.h>

#include "replication.h"
#include "replication_log.h"

int main(void)
{
    printf("===== TEST REPLICATION =====\n");

    /* Test 1 : Initialisation */
    assert(replication_init() == 1);

    /* Impossible d'initialiser deux fois */
    assert(replication_init() == 0);

    printf("Test 1 OK : Initialisation\n");

    /* Test 2 : Ajouter trois Replicas */
    assert(replication_add_replica(
        1, "192.168.1.11") == 1);

    assert(replication_add_replica(
        2, "192.168.1.12") == 1);

    assert(replication_add_replica(
        3, "192.168.1.13") == 1);

    printf("Test 2 OK : Ajout des Replicas\n");

    /* Test 3 : Refuser un quatrieme Replica */
    assert(replication_add_replica(
        4, "192.168.1.14") == 0);

    printf("Test 3 OK : Capacite maximale\n");

    /* Test 4 : Ajouter des operations au journal */
    assert(replication_log_append("Alice", 100));
    assert(replication_log_append("Bob", 200));
    assert(replication_log_append("Charlie", 300));
    assert(replication_log_append("David", 400));
    assert(replication_log_append("Alice", 500));

    assert(replication_log_last_sequence() == 5);

    printf("Test 4 OK : Journal de replication\n");

    /* Test 5 : Simuler les ACK */
    assert(replication_update_sequence(1, 5) == 1);
    assert(replication_update_sequence(2, 3) == 1);
    assert(replication_update_sequence(3, 1) == 1);

    printf("Test 5 OK : Mise a jour des sequences\n");

    /* Test 6 : Refuser une sequence impossible */
    assert(replication_update_sequence(1, 10) == 0);

    /* Refuser un retour en arriere */
    assert(replication_update_sequence(2, 2) == 0);

    printf("Test 6 OK : Sequences invalides\n");

    /* Afficher l'etat actuel */
    replication_status();

    /* Test 7 : Deconnecter le Replica 2 */
    assert(replication_remove_replica(2) == 1);

    /* Impossible de le retirer deux fois */
    assert(replication_remove_replica(2) == 0);

    printf("Test 7 OK : Suppression Replica\n");

    /* Test 8 : Refuser un ID deja existant */
    assert(replication_add_replica(
        1, "192.168.1.15") == 0);

    printf("Test 8 OK : Doublon refuse\n");

    /* Test 9 : Reconnexion */
    assert(replication_add_replica(
        2, "192.168.1.12") == 1);

    assert(replication_update_sequence(2, 5) == 1);

    printf("Test 9 OK : Reconnexion Replica\n");

    replication_status();

    /* Test 10 : Fermeture */
    replication_close();

    assert(replication_add_replica(
        4, "192.168.1.14") == 0);

    printf("Test 10 OK : Fermeture\n");

    printf("\nALL TESTS PASSED\n");

    return 0;
}