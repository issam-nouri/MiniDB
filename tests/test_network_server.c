#include "network.h"
#include <stdio.h>

int main(int argc, char *argv[])
{
    if (network_init() != 0)
        return 1;

    /* Utiliser l'adresse IP donnee en argument */
    const char *ip = "127.0.0.1";

    if (argc > 1)
        ip = argv[1];

    NetSocket server = network_create_server_on(ip, 5000);

    if (server == NET_INVALID_SOCKET)
    {
        network_cleanup();
        return 1;
    }
    printf("Serveur demarre sur %s:5000\n", ip);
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