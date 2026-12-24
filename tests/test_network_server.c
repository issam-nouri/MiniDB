#include "network.h"
#include <stdio.h>

int main(void)
{
    if (network_init() != 0)
        return 1;

    NetSocket server = network_create_server(5000);

    if (server == NET_INVALID_SOCKET)
    {
        network_cleanup();
        return 1;
    }

    printf("Serveur demarre sur le port 5000\n");
    printf("En attente d'un client...\n");

    NetSocket client = network_accept(server);

    if (client == NET_INVALID_SOCKET)
    {
        network_close(server);
        network_cleanup();
        return 1;
    }

    printf("Client connecte avec succes.\n");

    network_close(client);
    network_close(server);
    network_cleanup();

    return 0;
}