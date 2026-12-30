#include "network.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

#ifndef _WIN32
#include <sys/select.h>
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

/* Creer un serveur local */
NetSocket network_create_server(int port)
{
    return network_create_server_on("127.0.0.1", port);
}

/* Creer le serveur TCP */
NetSocket network_create_server_on(const char *ip, int port)
{
    if (ip == NULL || port < 1 || port > 65535)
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
    /* Convertir l'adresse IP */
    if (inet_pton(AF_INET, ip, &address.sin_addr) != 1)
    {
        printf("Adresse IP invalide\n");
        network_close(server);
        return NET_INVALID_SOCKET;
    }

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
    int invalid = 0;

    buffer[0] = '\0';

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

        /* Erreur ou fermeture de la connexion */
        if (received <= 0)
        {
            buffer[0] = '\0';

            if (received == 0 && total == 0 && !invalid)
                return 0;

            return -1;
        }

        /* Fin du message */
        if (c == '\n')
        {
            if (invalid)
                return -1;

            if (total > 0 && buffer[total - 1] == '\r')
                total--;

            buffer[total] = '\0';

            return total == 0 ? -1 : (int)total;
        }

        /* Ignorer le reste du message invalide */
        if (invalid)
            continue;

        /* Message invalide ou trop long */
        if (c == '\0' || total >= size - 1)
        {
            invalid = 1;
            buffer[0] = '\0';
            continue;
        }

        buffer[total++] = c;
    }
}
/* Surveiller plusieurs sockets */
int network_wait_readable(const NetSocket *sockets, int count,
                          int *ready, int timeout_ms)
{
    if (sockets == NULL || ready == NULL ||
        count <= 0 || count > FD_SETSIZE || timeout_ms < 0)
        return -1;

    fd_set read_set;
    FD_ZERO(&read_set);

#ifndef _WIN32
    int max_socket = 0;
#endif

    /* Ajouter les sockets a surveiller */
    for (int i = 0; i < count; i++)
    {
        ready[i] = 0;

        if (sockets[i] == NET_INVALID_SOCKET)
            continue;

#ifndef _WIN32
        if (sockets[i] < 0 || sockets[i] >= FD_SETSIZE)
            return -1;

        if (sockets[i] > max_socket)
            max_socket = sockets[i];
#endif

        FD_SET(sockets[i], &read_set);
    }

    /* Verifier la presence de sockets valides */
    int valid = 0;

    for (int i = 0; i < count; i++)
    {
        if (sockets[i] != NET_INVALID_SOCKET)
            valid++;
    }

    if (valid == 0)
        return -1;

    /* Configurer le temps d'attente */
    struct timeval timeout;

    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;

    /* Attendre les sockets disponibles */
#ifdef _WIN32
    int result = select(0, &read_set, NULL, NULL, &timeout);
#else
    int result = select(max_socket + 1, &read_set,
                        NULL, NULL, &timeout);
#endif

    if (result <= 0)
        return result;

    /* Identifier les sockets disponibles */
    int ready_count = 0;

    for (int i = 0; i < count; i++)
    {
        if (sockets[i] != NET_INVALID_SOCKET &&
            FD_ISSET(sockets[i], &read_set))
        {
            ready[i] = 1;
            ready_count++;
        }
    }

    return ready_count;
}

/* Configurer les delais d'attente */
int network_set_timeout(NetSocket sock, int timeout_ms)
{
    if (sock == NET_INVALID_SOCKET || timeout_ms <= 0)
        return -1;

#ifdef _WIN32
    DWORD timeout = (DWORD)timeout_ms;

    if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                   (const char *)&timeout, sizeof(timeout)) != 0)
        return -1;

    if (setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO,
                   (const char *)&timeout, sizeof(timeout)) != 0)
        return -1;
#else
    struct timeval timeout;

    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;

    if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)) != 0)
        return -1;

    if (setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO,
                   &timeout, sizeof(timeout)) != 0)
        return -1;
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