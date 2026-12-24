#include "network.h"
#include <stdio.h>

int main(void)
{
    if (network_init() != 0)
        return 1;

    printf("Connexion au serveur...\n");

    NetSocket client = network_connect("127.0.0.1", 5000);

    if (client == NET_INVALID_SOCKET)
    {
        network_cleanup();
        return 1;
    }

    printf("Connexion au serveur reussie.\n");

    network_close(client);
    network_cleanup();

    return 0;
}