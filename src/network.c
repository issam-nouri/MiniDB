#include "network.h"
#include <stdio.h>

#ifndef _WIN32
#include <unistd.h>
#endif

/* Initialiser le reseau */
int network_init(void)
{
#ifdef _WIN32
    WSADATA data;

    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        printf("Erreur initialisation Winsock\n");
        return -1;
    }
#endif

    return 0;
}

/* Fermer une socket */
void network_close(NetSocket sock)
{
    if (sock == NET_INVALID_SOCKET)
        return;

#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif
}

/* Liberer les ressources reseau */
void network_cleanup(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}