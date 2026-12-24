#include "network.h"
#include <stdio.h>
#include <string.h>

int main(void)
{
    if (network_init() != 0)
        return 1;

    NetSocket client = network_connect("127.0.0.1", 5000);

    if (client == NET_INVALID_SOCKET)
    {
        network_cleanup();
        return 1;
    }

    printf("Connexion au serveur reussie.\n");

    char buffer[256];
    int result = 1;

    /* Recevoir le message du serveur */
    if (network_receive_line(client, buffer, sizeof(buffer)) > 0)
    {
        printf("Message recu : %s\n", buffer);

        if (strcmp(buffer, "SET 1 nabila 100") == 0)
        {
            /* Envoyer la confirmation */
            const char *ack = "ACK 1\n";

            if (network_send_all(client, ack, strlen(ack)) == 0)
            {
                printf("Confirmation envoyee : %s", ack);
                printf("Test client reussi.\n");
                result = 0;
            }
        }
    }

    network_close(client);
    network_cleanup();

    return result;
}