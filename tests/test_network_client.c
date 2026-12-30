#include "network.h"
#include <stdio.h>

int main(int argc, char *argv[])
{
    if (network_init() != 0)
        return 1;

    /* Adresse IP du serveur */
    const char *ip = "127.0.0.1";

    if (argc > 1)
        ip = argv[1];

    printf("Connexion au serveur %s:5000...\n", ip);

    NetSocket client = network_connect(ip, 5000);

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