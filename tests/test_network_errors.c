#include "network.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

/* Tester un message trop long */
static void test_long_message(void)
{
    NetSocket server = network_create_server(5002);
    assert(server != NET_INVALID_SOCKET);

    NetSocket client = network_connect("127.0.0.1", 5002);
    assert(client != NET_INVALID_SOCKET);

    NetSocket connection = network_accept(server);
    assert(connection != NET_INVALID_SOCKET);

    const char *message = "SET 1 nabila 100\n";
    char buffer[8];

    assert(network_send_all(connection, message, strlen(message)) == 0);

    assert(network_receive_line(client, buffer, sizeof(buffer)) == -1);

    network_close(client);
    network_close(connection);
    network_close(server);

    printf("Test message trop long reussi.\n");
}

/* Tester une deconnexion pendant la reception */
static void test_incomplete_message(void)
{
    NetSocket server = network_create_server(5003);
    assert(server != NET_INVALID_SOCKET);

    NetSocket client = network_connect("127.0.0.1", 5003);
    assert(client != NET_INVALID_SOCKET);

    NetSocket connection = network_accept(server);
    assert(connection != NET_INVALID_SOCKET);

    /* Message sans retour a la ligne */
    const char *message = "SET 1 nabila";
    char buffer[256];

    assert(network_send_all(connection, message, strlen(message)) == 0);

    network_close(connection);

    assert(network_receive_line(client, buffer, sizeof(buffer)) == -1);

    network_close(client);
    network_close(server);

    printf("Test message incomplet reussi.\n");
}

int main(void)
{
    assert(network_init() == 0);

    test_long_message();
    test_incomplete_message();

    network_cleanup();

    printf("Tous les tests des erreurs reseau sont passes.\n");

    return 0;
}