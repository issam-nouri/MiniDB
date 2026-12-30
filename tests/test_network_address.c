#include "network.h"
#include <stdio.h>
#include <assert.h>

int main(void)
{
    assert(network_init() == 0);

    /* Adresse IP nulle */
    assert(network_create_server_on(NULL, 5008) == NET_INVALID_SOCKET);
    printf("Test adresse NULL reussi.\n");

    /* Adresse IP invalide */
    assert(network_create_server_on("999.999.999.999", 5008) == NET_INVALID_SOCKET);
    printf("Test adresse invalide reussi.\n");

    /* Ports invalides */
    assert(network_create_server_on("127.0.0.1", 0) == NET_INVALID_SOCKET);
    assert(network_create_server_on("127.0.0.1", 70000) == NET_INVALID_SOCKET);
    printf("Test ports invalides reussi.\n");

    /* Creer le serveur */
    NetSocket server = network_create_server_on("127.0.0.1", 5008);
    assert(server != NET_INVALID_SOCKET);

    /* Connecter le client */
    NetSocket client = network_connect("127.0.0.1", 5008);
    assert(client != NET_INVALID_SOCKET);

    /* Accepter la connexion */
    NetSocket connection = network_accept(server);
    assert(connection != NET_INVALID_SOCKET);

    printf("Test connexion reussi.\n");

    network_close(connection);
    network_close(client);
    network_close(server);

    network_cleanup();

    printf("Tous les tests des adresses IP sont passes.\n");

    return 0;
}