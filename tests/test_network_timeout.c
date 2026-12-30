#include "network.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

int main(void)
{
    assert(network_init() == 0);

    NetSocket server = network_create_server(5005);
    assert(server != NET_INVALID_SOCKET);

    NetSocket client = network_connect("127.0.0.1", 5005);
    assert(client != NET_INVALID_SOCKET);

    NetSocket connection = network_accept(server);
    assert(connection != NET_INVALID_SOCKET);

    /* Configurer un timeout de 2 secondes */
    assert(network_set_timeout(connection, 2000) == 0);

    printf("Timeout configure.\n");

    /* Envoyer un message incomplet */
    const char *message = "ACK 1";

    assert(network_send_all(client, message, strlen(message)) == 0);

    printf("Message incomplet envoye.\n");

    char buffer[256];

    /* Attendre la fin du message */
    assert(network_receive_line(connection, buffer,
                                sizeof(buffer)) == -1);

    printf("Test timeout de reception reussi.\n");

    network_close(client);
    network_close(connection);
    network_close(server);
    network_cleanup();

    printf("Tous les tests timeout sont passes.\n");

    return 0;
}