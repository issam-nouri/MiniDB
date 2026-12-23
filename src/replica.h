#ifndef REPLICA_H
#define REPLICA_H

#include "snapshot.h"
#include <stdint.h>

/* Replica return convention (unchanged) */
#define REPLICA_OK               0  /* Applied or handled normally */
#define REPLICA_ALREADY_APPLIED  1  /* Older sequence (< last_seq), ignored */
#define REPLICA_RESEND_ACK       2  /* Same sequence (== last_seq), re-send ACK */
#define REPLICA_GAP_DETECTED     3  /* Future sequence (> last_seq + 1), send SYNC */
#define REPLICA_ERROR           -1  /* Invalid input, corrupt snapshot, or I/O error */

#define REPLICA_MAX_KEY_LEN        SNAPSHOT_MAX_KEY_LEN
#define REPLICA_MAX_SNAPSHOT_BYTES SNAPSHOT_MAX_FILE_BYTES

/* Core Replica API */
int      replica_init(int replica_id); /* PC2=1, PC3=2, PC4=3 */
int      replica_connect(const char *ip, int port);
int      replica_apply_set(uint64_t sequence, const char *key, int value);
uint64_t replica_last_sequence(void);
int      replica_save_state(void);
void     replica_close(void);

/* Snapshot resynchronization & protocol handling */
int replica_restore_snapshot(const char *filename);
int replica_handle_command(const char *line);

#ifdef MINIDB_USE_NETWORK
int replica_process_next_message(void);
#endif

#endif