#ifndef REPLICATION_H
#define REPLICATION_H

#include <stdint.h>

#define MAX_REPLICAS 3
#define QUORUM 3
#define ACK_TIMEOUT_MS 3000

/* Informations d'un Replica */
typedef struct
{
    int id;
    char ip[64];
    int connected;
    uint64_t last_sequence;

} ReplicaInfo;

/* Gestionnaire de replication */
typedef struct
{
    ReplicaInfo replicas[MAX_REPLICAS];

    int replica_count;
    int initialized;

} ReplicationManager;

/* Initialisation */
int replication_init(void);

/* Gestion des Replicas */
int replication_add_replica(int id, const char *ip);

int replication_remove_replica(int id);

int replication_update_sequence(
    int id,
    uint64_t sequence
);

/* Replication des operations */
int replication_set(const char *key, int value);

int replication_broadcast(
    uint64_t sequence,
    const char *key,
    int value
);

/* Gestion des confirmations */
int replication_wait_ack(uint64_t sequence);

/* Resynchronisation */
int replication_sync(int replica_id);

/* Affichage de l'etat des Replicas */
void replication_status(void);

/* Fermeture */
void replication_close(void);

#endif