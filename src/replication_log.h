#ifndef MINIDB_REPLICATION_LOG_H
#define MINIDB_REPLICATION_LOG_H

#include <stdint.h>

#define REPLICATION_LOG_PATH "data/replication.log"
#define REPLICATION_KEY_SIZE 50

/* Un seul journal ouvert, un seul thread d'ecriture. 1 = succes, 0 = erreur. */
int replication_log_init(const char *path);
uint64_t replication_log_last_sequence(void);

/* Le journal attribue le numero. En cas d'echec, ne pas confirmer le SET. */
int replication_log_append(const char *key, int value);

/* La cle reste valide pendant l'appel. Retourner 1 pour continuer.
   Ne pas modifier le journal pendant le parcours. */
typedef int (*ReplicationVisitor)(uint64_t seq, const char *key,
                                  int value, void *context);
int replication_log_replay(uint64_t first, ReplicationVisitor visit, void *context);
int replication_log_close(void);

#endif
