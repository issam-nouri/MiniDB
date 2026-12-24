#include "network.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

#ifndef _WIN32
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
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

/* Creer le serveur TCP */
NetSocket network_create_server(int port)
{
    if (port < 1 || port > 65535)
        return NET_INVALID_SOCKET;

    /* Creer une socket TCP */
    NetSocket server = socket(AF_INET, SOCK_STREAM, 0);

    if (server == NET_INVALID_SOCKET)
    {
        printf("Erreur creation socket\n");
        return NET_INVALID_SOCKET;
    }

    /* Configurer l'adresse du serveur */
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));

    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    /* Associer la socket au port */
    if (bind(server, (struct sockaddr *)&address, sizeof(address)) != 0)
    {
        printf("Erreur bind\n");
        network_close(server);
        return NET_INVALID_SOCKET;
    }

    /* Attendre les connexions */
    if (listen(server, 3) != 0)
    {
        printf("Erreur listen\n");
        network_close(server);
        return NET_INVALID_SOCKET;
    }

    return server;
}

/* Accepter la connexion d'un client */
NetSocket network_accept(NetSocket server)
{
    if (server == NET_INVALID_SOCKET)
        return NET_INVALID_SOCKET;

    NetSocket client = accept(server, NULL, NULL);

    if (client == NET_INVALID_SOCKET)
    {
        printf("Erreur accept\n");
        return NET_INVALID_SOCKET;
    }

    return client;
}

/* Connecter un client au serveur */
NetSocket network_connect(const char *ip, int port)
{
    if (ip == NULL || port < 1 || port > 65535)
        return NET_INVALID_SOCKET;

    /* Creer la socket du client */
    NetSocket client = socket(AF_INET, SOCK_STREAM, 0);

    if (client == NET_INVALID_SOCKET)
    {
        printf("Erreur creation socket client\n");
        return NET_INVALID_SOCKET;
    }

    /* Configurer l'adresse du serveur */
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));

    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &address.sin_addr) != 1)
    {
        printf("Adresse IP invalide\n");
        network_close(client);
        return NET_INVALID_SOCKET;
    }

    /* Se connecter au serveur */
    if (connect(client, (struct sockaddr *)&address, sizeof(address)) != 0)
    {
        printf("Erreur connexion au serveur\n");
        network_close(client);
        return NET_INVALID_SOCKET;
    }

    return client;
}

/* Envoyer toutes les donnees */
int network_send_all(NetSocket sock, const void *data, size_t length)
{
    if (sock == NET_INVALID_SOCKET || data == NULL)
        return -1;

    const char *buffer = data;
    size_t total = 0;

    while (total < length)
    {
        size_t remaining = length - total;

#ifdef _WIN32
        int size = remaining > INT_MAX ? INT_MAX : (int)remaining;
        int sent = send(sock, buffer + total, size, 0);

        if (sent < 0 && WSAGetLastError() == WSAEINTR)
            continue;
#else
        ssize_t sent = send(sock, buffer + total, remaining, MSG_NOSIGNAL);

        if (sent < 0 && errno == EINTR)
            continue;
#endif

        if (sent <= 0)
            return -1;

        total += sent;
    }

    return 0;
}

/* Recevoir un message jusqu'au retour a la ligne */
int network_receive_line(NetSocket sock, char *buffer, size_t size)
{
    if (sock == NET_INVALID_SOCKET || buffer == NULL ||
        size < 2 || size > INT_MAX)
        return -1;

    size_t total = 0;
    char c;

    while (1)
    {
#ifdef _WIN32
        int received = recv(sock, &c, 1, 0);

        if (received < 0 && WSAGetLastError() == WSAEINTR)
            continue;
#else
        ssize_t received = recv(sock, &c, 1, 0);

        if (received < 0 && errno == EINTR)
            continue;
#endif

        /* Erreur de reception */
        if (received < 0)
            return -1;

        /* Connexion fermee */
        if (received == 0)
            return total == 0 ? 0 : -1;

        /* Fin du message */
        if (c == '\n')
        {
            if (total > 0 && buffer[total - 1] == '\r')
                total--;

            buffer[total] = '\0';

            if (total == 0)
                return -1;

            return (int)total;
        }

        /* Message invalide ou trop long */
        if (c == '\0' || total >= size - 1)
            return -1;

        buffer[total++] = c;
    }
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