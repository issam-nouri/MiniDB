#include "network.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

int main(void)
{
    assert(network_init() == 0);

    NetSocket server = network_create_server(5006);
    assert(server != NET_INVALID_SOCKET);

    NetSocket client = network_connect("127.0.0.1", 5006);
    assert(client != NET_INVALID_SOCKET);

    NetSocket connection = network_accept(server);
    assert(connection != NET_INVALID_SOCKET);

    /* Simuler le contenu d'un snapshot */
    unsigned char data[] = {0x41, 0x00, 0x0A, 0xFF, 0x42};

    const char *begin = "SNAPSHOT_BEGIN 10 5\n";
    const char *end = "SNAPSHOT_END 10\n";

    /* Envoyer le snapshot */
    assert(network_send_all(connection, begin, strlen(begin)) == 0);
    assert(network_send_all(connection, data, sizeof(data)) == 0);
    assert(network_send_all(connection, end, strlen(end)) == 0);

    char buffer[256];

    /* Recevoir le debut */
    assert(network_receive_line(client, buffer, sizeof(buffer)) > 0);
    assert(strcmp(buffer, "SNAPSHOT_BEGIN 10 5") == 0);

    printf("Debut du snapshot recu.\n");

    /* Recevoir les donnees binaires */
    unsigned char received[sizeof(data)];
    size_t total = 0;

    while (total < sizeof(received))
    {
        int n = recv(client, (char *)received + total,
                     sizeof(received) - total, 0);

        assert(n > 0);
        total += n;
    }

    assert(memcmp(data, received, sizeof(data)) == 0);

    printf("Donnees binaires recues correctement.\n");

    /* Recevoir la fin */
    assert(network_receive_line(client, buffer, sizeof(buffer)) > 0);
    assert(strcmp(buffer, "SNAPSHOT_END 10") == 0);

    printf("Fin du snapshot recue.\n");

    network_close(client);
    network_close(connection);
    network_close(server);
    network_cleanup();

    printf("Test transfert binaire reussi.\n");

    return 0;
}