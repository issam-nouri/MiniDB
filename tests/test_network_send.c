#include "network.h"
#include <stdio.h>
#include <string.h>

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

    printf("Serveur en attente d'un client...\n");

    NetSocket client = network_accept(server);

    if (client == NET_INVALID_SOCKET)
    {
        network_close(server);
        network_cleanup();
        return 1;
    }

    printf("Client connecte.\n");

    /* Envoyer une operation SET */
    const char *message = "SET 1 nabila 100\n";
    char buffer[256];
    int result = 1;

    if (network_send_all(client, message, strlen(message)) == 0)
    {
        printf("Message envoye : %s", message);

        /* Recevoir la confirmation */
        if (network_receive_line(client, buffer, sizeof(buffer)) > 0)
        {
            printf("Reponse recue : %s\n", buffer);

            if (strcmp(buffer, "ACK 1") == 0)
            {
                printf("Test serveur reussi.\n");
                result = 0;
            }
        }
    }

    network_close(client);
    network_close(server);
    network_cleanup();

    return result;
}