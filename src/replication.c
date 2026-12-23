#include "replication.h"
#include "replication_log.h"
#include "storage.h"
#include "btree_ram.h"

#include <stdio.h>
#include <string.h>
#include <inttypes.h>

/* Gestionnaire principal de replication */
static ReplicationManager manager = {0};

/* Collecter les dernieres valeurs du journal */
static int collect_set(
    uint64_t sequence,
    const char *key,
    int value,
    void *context
)
{
    (void)sequence;

    return btree_ram_set(
        (BTreeRam *)context,
        key,
        value
    );
}

/* Restaurer une cle si necessaire */
static int restore_key(
    const char *key,
    int value,
    void *context
)
{
    (void)context;

    int current;

    /* La valeur est deja correcte */
    if (storage_get(key, &current) &&
        current == value)
    {
        return 1;
    }

    /* Restaurer la valeur */
    return storage_set(key, value);
}

/* Recuperation du Primary */
static int primary_recover(void)
{
    BTreeRam latest;

    /* Initialiser un B-tree temporaire */
    btree_ram_init(&latest);

    /* Recuperer les dernieres valeurs */
    int ok = replication_log_replay(
        1,
        collect_set,
        &latest
    );

    /* Restaurer le stockage local */
    if (ok)
    {
        ok = btree_ram_foreach(
            &latest,
            restore_key,
            NULL
        );
    }

    /* Liberer la memoire */
    btree_ram_free(&latest);

    return ok;
}


int replication_init(void)
{
    if (manager.initialized)
        return 0;

    memset(&manager, 0, sizeof(manager));

    if (!replication_log_init(REPLICATION_LOG_PATH))
        return 0;

    /* Recuperation apres une panne */
    if (!primary_recover())
    {
        replication_log_close();
        return 0;
    }

    manager.replica_count = 0;
    manager.initialized = 1;

    return 1;
}

/* Fermer le gestionnaire de replication */
void replication_close(void)
{
    if (!manager.initialized)
        return;

    replication_log_close();

    memset(&manager, 0, sizeof(manager));
}

/* Ajouter un Replica connecté */
int replication_add_replica(int id, const char *ip)
{
    if (!manager.initialized)
        return 0;

    if (id <= 0 || ip == NULL || ip[0] == '\0')
        return 0;

    if (strlen(ip) >= sizeof(manager.replicas[0].ip))
        return 0;

    if (manager.replica_count >= MAX_REPLICAS)
        return 0;

    /* Vérifier que l'identifiant n'existe pas déjà */
    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        if (manager.replicas[i].connected &&
            manager.replicas[i].id == id)
        {
            return 0;
        }
    }

    /* Chercher une position libre */
    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        if (!manager.replicas[i].connected)
        {
            ReplicaInfo *replica = &manager.replicas[i];

            replica->id = id;
            strcpy(replica->ip, ip);
            replica->connected = 1;
            replica->last_sequence = 0;

            manager.replica_count++;

            return 1;
        }
    }

    return 0;
}

/* Retirer un Replica déconnecté */
int replication_remove_replica(int id)
{
    if (!manager.initialized)
        return 0;

    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        ReplicaInfo *replica = &manager.replicas[i];

        if (replica->connected && replica->id == id)
        {
            memset(replica, 0, sizeof(ReplicaInfo));

            manager.replica_count--;

            return 1;
        }
    }

    return 0;
}

/* Actualiser la progression d'un Replica */
int replication_update_sequence(
    int id,
    uint64_t sequence
)
{
    if (!manager.initialized)
        return 0;

    /* Le Replica ne peut pas dépasser le Primary */
    if (sequence > replication_log_last_sequence())
        return 0;

    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        ReplicaInfo *replica = &manager.replicas[i];

        if (replica->connected && replica->id == id)
        {
            /* Empêcher le retour en arrière */
            if (sequence < replica->last_sequence)
                return 0;

            replica->last_sequence = sequence;

            return 1;
        }
    }

    return 0;
}

/* Afficher l'etat du Primary et des Replicas */
void replication_status(void)
{
    if (!manager.initialized)
    {
        printf("Replication not initialized.\n");
        return;
    }

    uint64_t primary_sequence =
        replication_log_last_sequence();

    printf("\n========== REPLICATION STATUS ==========\n");

    printf("Primary sequence : %" PRIu64 "\n",
           primary_sequence);

    printf("Connected replicas : %d/%d\n\n",
           manager.replica_count,
           MAX_REPLICAS);

    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        ReplicaInfo *replica = &manager.replicas[i];

        if (replica->connected)
        {
            printf("Replica ID : %d\n", replica->id);

            printf("IP : %s\n", replica->ip);

            printf("Status : ONLINE\n");

            printf("Last sequence : %" PRIu64 "\n",
                   replica->last_sequence);

            printf("Replication lag : %" PRIu64 "\n",
                   primary_sequence - replica->last_sequence);

            printf("----------------------------------------\n");
        }
    }

    printf("========================================\n\n");
}

/* Enregistrer une operation dans le journal
   puis l'appliquer au stockage local */
int replication_set(const char *key, int value)
{
    if (!manager.initialized)
        return 0;

    if (key == NULL || key[0] == '\0')
        return 0;

    /* Etape 1 : Journal de replication */
    if (!replication_log_append(key, value))
    {
        fprintf(stderr,
                "Error: replication log failed.\n");

        return 0;
    }

    /* Etape 2 : Recuperer la sequence */
    uint64_t sequence =
        replication_log_last_sequence();

    /* Etape 3 : Stockage local */
    if (!storage_set(key, value))
    {
        fprintf(stderr,
                "Error: local storage failed "
                "at sequence %" PRIu64 ".\n",
                sequence);

        /* Arreter les ecritures avant recuperation */
        replication_close();

        return 0;
    }

    /* Etape 4 : Broadcast */
    int sent_count = replication_broadcast(
        sequence,
        key,
        value
    );

    printf("Broadcast : %d/%d replicas\n",
        sent_count,
        manager.replica_count);

    /* Etape 5 : Attente des ACK (prochainement) */

    printf("Local SET OK | Sequence: %" PRIu64
           " | Key: %s | Value: %d\n",
           sequence, key, value);

    return 1;
}

/* Simulation temporaire de l'envoi reseau */
static int send_to_replica(
    const ReplicaInfo *replica,
    const char *message
)
{
    if (!replica || !replica->connected || !message)
        return 0;

    printf("[SEND] Replica %d (%s) : %s",
           replica->id,
           replica->ip,
           message);

    return 1;
}


/* Transmettre une operation aux Replicas connectes */
int replication_broadcast(
    uint64_t sequence,
    const char *key,
    int value
)
{
    if (!manager.initialized)
        return 0;

    if (!key || key[0] == '\0')
        return 0;

    if (sequence == 0)
        return 0;

    char message[256];

    /* Construire le message */
    int n = snprintf(
        message,
        sizeof(message),
        "SET %" PRIu64 " %s %d\n",
        sequence,
        key,
        value
    );

    if (n < 0 || (size_t)n >= sizeof(message))
        return 0;

    int sent_count = 0;

    /* Parcourir les Replicas */
    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        ReplicaInfo *replica = &manager.replicas[i];

        if (!replica->connected)
            continue;

        if (send_to_replica(replica, message))
        {
            sent_count++;
        }
        else
        {
            fprintf(stderr,
                    "Send failed to Replica %d\n",
                    replica->id);
        }
    }

    return sent_count;
}


/* Verifier les confirmations des Replicas */
int replication_wait_ack(uint64_t sequence)
{
    if (!manager.initialized)
        return 0;

    if (sequence == 0 ||
        sequence > replication_log_last_sequence())
        return 0;

    /* Le Primary a deja applique l'operation */
    int confirmations = 1;

    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        ReplicaInfo *replica = &manager.replicas[i];

        if (!replica->connected)
            continue;

        if (replica->last_sequence >= sequence)
        {
            confirmations++;

            printf("[ACK] Replica %d - Sequence %" PRIu64 "\n",
                   replica->id,
                   sequence);
        }
    }

    printf("Confirmations : %d/%d\n",
           confirmations,
           MAX_REPLICAS + 1);

    if (confirmations >= QUORUM)
    {
        printf("QUORUM REACHED\n");
        return 1;
    }

    printf("QUORUM NOT REACHED\n");

    return 0;
}

/* Envoyer une operation manquante a un Replica */
static int sync_callback(
    uint64_t sequence,
    const char *key,
    int value,
    void *context
)
{
    ReplicaInfo *replica = (ReplicaInfo *)context;

    if (!replica || !replica->connected)
        return 0;

    char message[256];

    int n = snprintf(
        message,
        sizeof(message),
        "SET %" PRIu64 " %s %d\n",
        sequence,
        key,
        value
    );

    if (n < 0 || (size_t)n >= sizeof(message))
        return 0;

    if (!send_to_replica(replica, message))
        return 0;

    return 1;
}

/* Resynchroniser un Replica */
int replication_sync(int replica_id)
{
    if (!manager.initialized)
        return 0;

    ReplicaInfo *replica = NULL;

    /* Chercher le Replica */
    for (int i = 0; i < MAX_REPLICAS; i++)
    {
        if (manager.replicas[i].connected &&
            manager.replicas[i].id == replica_id)
        {
            replica = &manager.replicas[i];
            break;
        }
    }

    /* Replica introuvable */
    if (replica == NULL)
        return 0;

    uint64_t primary_sequence =
        replication_log_last_sequence();

    /* Verifier la coherence */
    if (replica->last_sequence > primary_sequence)
        return 0;

    /* Replica deja synchronise */
    if (replica->last_sequence == primary_sequence)
    {
        printf("Replica %d already synchronized.\n",
               replica_id);

        return 1;
    }

    /* Premiere operation manquante */
    uint64_t first_sequence =
        replica->last_sequence + 1;

    printf("\n===== SYNCHRONIZATION =====\n");

    printf("Replica ID : %d\n", replica_id);

    printf("From sequence : %" PRIu64 "\n",
           first_sequence);

    printf("To sequence : %" PRIu64 "\n",
           primary_sequence);

    /* Rejouer les operations manquantes */
    if (!replication_log_replay(
            first_sequence,
            sync_callback,
            replica))
    {
        fprintf(stderr,
                "Synchronization failed.\n");

        return 0;
    }

    printf("Missing operations sent.\n");

    return 1;
}



