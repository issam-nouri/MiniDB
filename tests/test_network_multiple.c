#include "network.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

int main(void)
{
    assert(network_init() == 0);

    NetSocket server = network_create_server(5001);
    assert(server != NET_INVALID_SOCKET);

    NetSocket client = network_connect("127.0.0.1", 5001);
    assert(client != NET_INVALID_SOCKET);

    NetSocket connection = network_accept(server);
    assert(connection != NET_INVALID_SOCKET);

    /* Envoyer plusieurs messages ensemble */
    const char *messages =
        "SET 1 nabila 100\n"
        "SET 2 zineb 200\n"
        "DELETE 3 nabila\n";

    assert(network_send_all(connection, messages, strlen(messages)) == 0);

    char buffer[256];

    /* Premier message */
    assert(network_receive_line(client, buffer, sizeof(buffer)) > 0);
    assert(strcmp(buffer, "SET 1 nabila 100") == 0);

    /* Deuxieme message */
    assert(network_receive_line(client, buffer, sizeof(buffer)) > 0);
    assert(strcmp(buffer, "SET 2 zineb 200") == 0);

    /* Troisieme message */
    assert(network_receive_line(client, buffer, sizeof(buffer)) > 0);
    assert(strcmp(buffer, "DELETE 3 nabila") == 0);

    /* Verifier la detection de la deconnexion */
    network_close(connection);

    assert(network_receive_line(client, buffer, sizeof(buffer)) == 0);

    network_close(client);
    network_close(server);
    network_cleanup();

    printf("Tous les tests de messages multiples sont passes.\n");

    return 0;
}