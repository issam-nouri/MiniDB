#include "network.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

int main(void)
{
    assert(network_init() == 0);

    NetSocket server = network_create_server(5004);
    assert(server != NET_INVALID_SOCKET);

    NetSocket replicas[3];
    NetSocket connections[3];
    int ready[3];

    /* Connecter les trois replicas */
    for (int i = 0; i < 3; i++)
    {
        replicas[i] = network_connect("127.0.0.1", 5004);
        assert(replicas[i] != NET_INVALID_SOCKET);

        connections[i] = network_accept(server);
        assert(connections[i] != NET_INVALID_SOCKET);

        printf("Replica %d connecte.\n", i + 1);
    }

    /* Tester le timeout */
    assert(network_wait_readable(connections, 3, ready, 1000) == 0);

    printf("Test timeout reussi.\n");

    /* Les replicas 2 et 3 envoient une confirmation */
    const char *ack = "ACK 1\n";

    assert(network_send_all(replicas[1], ack, strlen(ack)) == 0);
    assert(network_send_all(replicas[2], ack, strlen(ack)) == 0);

    /* Attendre et lire les confirmations */
    int received = 0;
    char buffer[256];

    while (received < 2)
    {
        int result = network_wait_readable(connections, 3,
                                           ready, 2000);

        assert(result > 0);
        assert(ready[0] == 0);

        for (int i = 0; i < 3; i++)
        {
            if (ready[i])
            {
                assert(network_receive_line(connections[i],
                                            buffer, sizeof(buffer)) > 0);

                assert(strcmp(buffer, "ACK 1") == 0);

                printf("Replica %d : %s\n", i + 1, buffer);
                received++;
            }
        }
    }

    printf("Test des confirmations reussi.\n");

    /* Deconnecter le replica 1 */
    network_close(replicas[0]);
    replicas[0] = NET_INVALID_SOCKET;

    assert(network_wait_readable(connections, 3, ready, 2000) == 1);
    assert(ready[0] == 1);

    assert(network_receive_line(connections[0],
                                buffer, sizeof(buffer)) == 0);

    printf("Test deconnexion replica 1 reussi.\n");

    /* Fermer les connexions */
    for (int i = 0; i < 3; i++)
    {
        network_close(replicas[i]);
        network_close(connections[i]);
    }

    network_close(server);
    network_cleanup();

    printf("Tous les tests select sont passes.\n");

    return 0;
}