#ifndef NETWORK_H
#define NETWORK_H

#include <stddef.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>

typedef SOCKET NetSocket;
#define NET_INVALID_SOCKET INVALID_SOCKET

#else
#include <sys/socket.h>

typedef int NetSocket;
#define NET_INVALID_SOCKET (-1)

#endif

/* Initialiser le reseau */
int network_init(void);

/* Creer le serveur TCP */
NetSocket network_create_server(int port);

/* Creer un serveur sur une adresse IP */
NetSocket network_create_server_on(const char *ip, int port);

/* Accepter un client */
NetSocket network_accept(NetSocket server);

/* Se connecter au serveur */
NetSocket network_connect(const char *ip, int port);

/* Envoyer toutes les donnees */
int network_send_all(NetSocket sock, const void *data, size_t length);

/* Recevoir une ligne */
int network_receive_line(NetSocket sock, char *buffer, size_t size);

/* Surveiller plusieurs sockets */
int network_wait_readable(const NetSocket *sockets, int count, int *ready, int timeout_ms);

/* Configurer les delais d'attente */
int network_set_timeout(NetSocket sock, int timeout_ms);

/* Fermer une socket */
void network_close(NetSocket sock);

/* Liberer les ressources reseau */
void network_cleanup(void);

#endif