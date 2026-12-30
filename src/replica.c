#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "replica.h"
#include "snapshot.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define PROTO_LINE_MAX  128
#define PROTO_CMD_MAX   1024
#define PATH_BUF_MAX    256
#define TMP_PATH_MAX    264

/*
 * Storage hooks (provided by Issam's storage.c, mocked in unit tests).
 * MiniDB storage convention: 1 = success, 0 = failure.
 */
extern int storage_set(const char *key, int value);
#ifdef MINIDB_HAS_DELETE
extern int storage_delete(const char *key);
#endif

#ifdef MINIDB_USE_NETWORK
#include "network.h"
#endif

typedef struct {
    int       initialized;
    int       connected;
    int       id;
    uint64_t  last_seq;
    char      state_file[PATH_BUF_MAX];
    char      snap_file[PATH_BUF_MAX];
#ifdef MINIDB_USE_NETWORK
    int       net_initialized;
    NetSocket sock;
#endif
} ReplicaState;

static ReplicaState g_state = {0};

/* ============================================================================
 * INTERNAL HELPERS
 * ========================================================================== */

static int sync_file(FILE *fp) {
    if (fflush(fp) != 0) return -1;
#ifdef _WIN32
    if (_commit(_fileno(fp)) != 0) return -1;
#else
    if (fsync(fileno(fp)) != 0) return -1;
#endif
    return 0;
}

static bool parse_u64_strict(const char *str, uint64_t *out) {
    if (!str || !isdigit((unsigned char)str[0])) return false;
    errno = 0;
    char *end = NULL;
    unsigned long long val = strtoull(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0') return false;
    *out = (uint64_t)val;
    return true;
}

static bool parse_int_strict(const char *str, int *out) {
    if (!str || str[0] == '\0') return false;
    if (str[0] == '-') {
        if (!isdigit((unsigned char)str[1])) return false;
    } else if (!isdigit((unsigned char)str[0])) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    long val = strtol(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0') return false;
    if (val < INT_MIN || val > INT_MAX) return false;
    *out = (int)val;
    return true;
}

static bool is_valid_key(const char *key) {
    if (!key || key[0] == '\0') return false;
    size_t len = 0;
    for (const char *p = key; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 32 || c == 127) { /* Reject whitespace and control chars */
            return false;
        }
        len++;
        if (len > REPLICA_MAX_KEY_LEN) {
            return false;
        }
    }
    return true;
}

/* Splits strictly on single ' '; rejects leading/trailing/consecutive spaces */
static int split_tokens(char *buf, char *tokens[], int max_tokens) {
    int count = 0;
    char *p = buf;

    if (*p == '\0' || *p == ' ') return -1;

    while (true) {
        if (count >= max_tokens) return -1;
        tokens[count++] = p;

        while (*p != '\0' && *p != ' ') {
            p++;
        }
        if (*p == '\0') break;

        *p++ = '\0';
        if (*p == '\0' || *p == ' ') return -1;
    }
    return count;
}

/* Loads a single uint64 sequence from disk; rejects corrupt or multi-line files */
static int load_state_file(const char *path, uint64_t *seq_out) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (errno == ENOENT) {
            *seq_out = 0; /* First startup */
            return 0;
        }
        return -1;
    }

    char buf[64];
    size_t pos = 0;
    int ch;

    while ((ch = fgetc(fp)) != EOF) {
        if (ch == '\0') {
            fclose(fp);
            return -1;
        }
        if (ch == '\n') {
            if (pos > 0 && buf[pos - 1] == '\r') {
                pos--;
            }
            /* Reject any trailing data after the first line */
            if (fgetc(fp) != EOF || ferror(fp)) {
                fclose(fp);
                return -1;
            }
            break;
        }
        if (pos > 0 && buf[pos - 1] == '\r') {
            fclose(fp);
            return -1;
        }
        if (pos + 1 >= sizeof(buf)) {
            fclose(fp);
            return -1;
        }
        buf[pos++] = (char)ch;
    }

    bool read_err = (ferror(fp) != 0);
    fclose(fp);

    if (read_err || pos == 0 || buf[pos - 1] == '\r') {
        return -1;
    }
    buf[pos] = '\0';

    return parse_u64_strict(buf, seq_out) ? 0 : -1;
}

static int send_protocol_line(const char *line) {
#ifdef MINIDB_USE_NETWORK
    if (!g_state.connected) return 0;
    size_t len = strlen(line);
    if (network_send_all(g_state.sock, line, len) != 0) {
        network_close(g_state.sock);
        g_state.sock = NET_INVALID_SOCKET;
        g_state.connected = 0;
        return -1;
    }
    return 0;
#else
    (void)line;
    return 0;
#endif
}

static int send_ack(uint64_t sequence) {
    char msg[PROTO_LINE_MAX];
    int n = snprintf(msg, sizeof(msg), "ACK %" PRIu64 "\n", sequence);
    if (n < 0 || (size_t)n >= sizeof(msg)) return -1;
    return send_protocol_line(msg);
}

static int send_sync(uint64_t expected_sequence) {
    char msg[PROTO_LINE_MAX];
    int n = snprintf(msg, sizeof(msg), "SYNC %" PRIu64 "\n", expected_sequence);
    if (n < 0 || (size_t)n >= sizeof(msg)) return -1;
    return send_protocol_line(msg);
}

static int send_pong(void) {
    return send_protocol_line("PONG\n");
}

static int send_error(uint64_t sequence) {
    char msg[PROTO_LINE_MAX];
    int n = snprintf(msg, sizeof(msg), "ERROR %" PRIu64 "\n", sequence);
    if (n < 0 || (size_t)n >= sizeof(msg)) return -1;
    return send_protocol_line(msg);
}

/* Strips a single trailing LF or CRLF; rejects bare or embedded CR/LF */
static int strip_eol_strict(char *buf) {
    size_t len = strlen(buf);
    if (len > 0 && buf[len - 1] == '\n') {
        buf[--len] = '\0';
        if (len > 0 && buf[len - 1] == '\r') {
            buf[--len] = '\0';
        }
    }
    if (strchr(buf, '\r') != NULL || strchr(buf, '\n') != NULL) {
        return -1;
    }
    return 0;
}

#ifdef MINIDB_USE_NETWORK
/* network_receive_line() strips trailing LF/CRLF, so any remaining CR/LF is invalid */
static bool has_cr_or_lf(const char *buf) {
    return (strchr(buf, '\r') != NULL || strchr(buf, '\n') != NULL);
}
#endif

#ifdef MINIDB_HAS_DELETE
static int apply_delete_internal(uint64_t sequence, const char *key) {
    if (!g_state.initialized || sequence == 0 || !is_valid_key(key)) {
        return REPLICA_ERROR;
    }
    if (sequence < g_state.last_seq) {
        return REPLICA_ALREADY_APPLIED;
    }
    if (sequence == g_state.last_seq) {
        if (g_state.connected && send_ack(sequence) != 0) return REPLICA_ERROR;
        return REPLICA_RESEND_ACK;
    }
    if (sequence - g_state.last_seq > 1) {
        if (g_state.connected && send_sync(g_state.last_seq + 1) != 0) return REPLICA_ERROR;
        return REPLICA_GAP_DETECTED;
    }

    /* MiniDB storage convention: 1 = success, 0 = failure */
    if (storage_delete(key) != 1) {
        if (g_state.connected) send_error(sequence);
        return REPLICA_ERROR;
    }

    uint64_t prev_seq = g_state.last_seq;
    g_state.last_seq = sequence;
    if (replica_save_state() != REPLICA_OK) {
        g_state.last_seq = prev_seq;
        if (g_state.connected) send_error(sequence);
        return REPLICA_ERROR;
    }
    if (g_state.connected && send_ack(sequence) != 0) return REPLICA_ERROR;
    return REPLICA_OK;
}
#endif

/* ============================================================================
 * CORE REPLICA API
 * ========================================================================== */

int replica_init(int replica_id) {
    if (replica_id <= 0) {
        return REPLICA_ERROR;
    }
    if (g_state.initialized) {
        replica_close();
    }

    memset(&g_state, 0, sizeof(g_state));
    g_state.id = replica_id;
#ifdef MINIDB_USE_NETWORK
    g_state.sock = NET_INVALID_SOCKET;
#endif

    int n1, n2;
#ifdef REPLICA_STATE_FILE
    n1 = snprintf(g_state.state_file, sizeof(g_state.state_file), "%s", REPLICA_STATE_FILE);
#else
    n1 = snprintf(g_state.state_file, sizeof(g_state.state_file), "replica_%d.state", replica_id);
#endif
#ifdef REPLICA_SNAPSHOT_FILE
    n2 = snprintf(g_state.snap_file, sizeof(g_state.snap_file), "%s", REPLICA_SNAPSHOT_FILE);
#else
    n2 = snprintf(g_state.snap_file, sizeof(g_state.snap_file), "replica_%d.snap", replica_id);
#endif
    if (n1 < 0 || (size_t)n1 >= sizeof(g_state.state_file) ||
        n2 < 0 || (size_t)n2 >= sizeof(g_state.snap_file)) {
        return REPLICA_ERROR;
    }

    uint64_t loaded_seq = 0;
    if (load_state_file(g_state.state_file, &loaded_seq) != 0) {
        return REPLICA_ERROR;
    }

    g_state.last_seq = loaded_seq;
    g_state.initialized = 1;
    return REPLICA_OK;
}

int replica_connect(const char *ip, int port) {
    if (!g_state.initialized || !ip || ip[0] == '\0' || port <= 0 || port > 65535) {
        return REPLICA_ERROR;
    }

#ifdef MINIDB_USE_NETWORK
    if (!g_state.net_initialized) {
        if (network_init() != 0) return REPLICA_ERROR;
        g_state.net_initialized = 1;
    }

    if (g_state.connected) {
        network_close(g_state.sock);
        g_state.sock = NET_INVALID_SOCKET;
        g_state.connected = 0;
    }

    NetSocket s = network_connect(ip, port);
    if (s == NET_INVALID_SOCKET) {
        return REPLICA_ERROR;
    }

    g_state.sock = s;
    g_state.connected = 1;

    char hello[PROTO_LINE_MAX];
    int n = snprintf(hello, sizeof(hello), "HELLO R%d %" PRIu64 "\n",
                     g_state.id, g_state.last_seq);
    if (n < 0 || (size_t)n >= sizeof(hello)) {
        network_close(g_state.sock);
        g_state.sock = NET_INVALID_SOCKET;
        g_state.connected = 0;
        return REPLICA_ERROR;
    }

    return send_protocol_line(hello);
#else
    (void)ip;
    (void)port;
    return REPLICA_ERROR;
#endif
}

int replica_apply_set(uint64_t sequence, const char *key, int value) {
    if (!g_state.initialized || sequence == 0 || !is_valid_key(key)) {
        return REPLICA_ERROR;
    }

    if (sequence < g_state.last_seq) {
        return REPLICA_ALREADY_APPLIED;
    }
    if (sequence == g_state.last_seq) {
        if (g_state.connected && send_ack(sequence) != 0) return REPLICA_ERROR;
        return REPLICA_RESEND_ACK;
    }
    if (sequence - g_state.last_seq > 1) {
        if (g_state.connected && send_sync(g_state.last_seq + 1) != 0) return REPLICA_ERROR;
        return REPLICA_GAP_DETECTED;
    }

    /* MiniDB storage convention: 1 = success, 0 = failure */
    if (storage_set(key, value) != 1) {
        if (g_state.connected) send_error(sequence);
        return REPLICA_ERROR;
    }

    /* Persist sequence BEFORE sending ACK */
    uint64_t prev_seq = g_state.last_seq;
    g_state.last_seq = sequence;

    if (replica_save_state() != REPLICA_OK) {
        g_state.last_seq = prev_seq;
        if (g_state.connected) send_error(sequence);
        return REPLICA_ERROR;
    }

    if (g_state.connected && send_ack(sequence) != 0) {
        return REPLICA_ERROR;
    }
    return REPLICA_OK;
}

uint64_t replica_last_sequence(void) {
    return g_state.last_seq;
}

int replica_save_state(void) {
    if (!g_state.initialized) return REPLICA_ERROR;

    char tmp_path[TMP_PATH_MAX];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_state.state_file);
    if (n < 0 || (size_t)n >= sizeof(tmp_path)) return REPLICA_ERROR;

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) return REPLICA_ERROR;

    int err = 0;
    if (fprintf(fp, "%" PRIu64 "\n", g_state.last_seq) < 0) err = 1;
    if (!err && sync_file(fp) != 0) err = 1;
    if (fclose(fp) != 0) err = 1;

    if (err) {
        remove(tmp_path);
        return REPLICA_ERROR;
    }

#ifdef _WIN32
    remove(g_state.state_file);
#endif
    if (rename(tmp_path, g_state.state_file) != 0) {
        remove(tmp_path);
        return REPLICA_ERROR;
    }
    return REPLICA_OK;
}

void replica_close(void) {
    if (!g_state.initialized) return;

    (void)replica_save_state();

#ifdef MINIDB_USE_NETWORK
    if (g_state.connected) {
        network_close(g_state.sock);
        g_state.sock = NET_INVALID_SOCKET;
        g_state.connected = 0;
    }
    if (g_state.net_initialized) {
        network_cleanup();
        g_state.net_initialized = 0;
    }
#endif

    g_state.initialized = 0;
}

/* ============================================================================
 * SNAPSHOT RESYNCHRONIZATION & PROTOCOL DISPATCH
 * ========================================================================== */

int replica_restore_snapshot(const char *filename) {
    if (!g_state.initialized || !filename || filename[0] == '\0') {
        return REPLICA_ERROR;
    }

    /* 1. Validate snapshot completely before touching live storage or last_seq */
    if (snapshot_validate(filename) != 0) {
        return REPLICA_ERROR;
    }

    uint64_t snap_seq = 0;
    if (snapshot_get_sequence(filename, &snap_seq) != 0) {
        return REPLICA_ERROR;
    }

    /* 2. Replace storage contents safely (with rollback inside snapshot_restore) */
    if (snapshot_restore(filename) != 0) {
        return REPLICA_ERROR;
    }

    /* 3. Persist snapshot sequence BEFORE sending ACK */
    uint64_t prev_seq = g_state.last_seq;
    g_state.last_seq = snap_seq;

    if (replica_save_state() != REPLICA_OK) {
        g_state.last_seq = prev_seq;
        return REPLICA_ERROR;
    }

    if (g_state.connected && send_ack(snap_seq) != 0) {
        return REPLICA_ERROR;
    }

    return REPLICA_OK;
}

int replica_handle_command(const char *line) {
    if (!g_state.initialized || !line) {
        return REPLICA_ERROR;
    }

    size_t len = strlen(line);
    if (len >= PROTO_CMD_MAX) {
        if (g_state.connected) send_error(0);
        return REPLICA_ERROR;
    }

    char buf[PROTO_CMD_MAX];
    memcpy(buf, line, len + 1);
    if (strip_eol_strict(buf) != 0) {
        if (g_state.connected) send_error(0);
        return REPLICA_ERROR;
    }

    char *tokens[4];
    int ntok = split_tokens(buf, tokens, 4);
    if (ntok < 1) {
        if (g_state.connected) send_error(0);
        return REPLICA_ERROR;
    }

    /* PING -> PONG */
    if (strcmp(tokens[0], "PING") == 0 && ntok == 1) {
        if (g_state.connected && send_pong() != 0) return REPLICA_ERROR;
        return REPLICA_OK;
    }

    /* SET <seq> <key> <value> */
    if (strcmp(tokens[0], "SET") == 0 && ntok == 4) {
        uint64_t seq = 0;
        if (!parse_u64_strict(tokens[1], &seq) || seq == 0) {
            if (g_state.connected) send_error(0);
            return REPLICA_ERROR;
        }
        int val = 0;
        if (!is_valid_key(tokens[2]) || !parse_int_strict(tokens[3], &val)) {
            if (g_state.connected) send_error(seq);
            return REPLICA_ERROR;
        }
        return replica_apply_set(seq, tokens[2], val);
    }

    /* DELETE <seq> <key> */
    if (strcmp(tokens[0], "DELETE") == 0 && ntok == 3) {
        uint64_t seq = 0;
        if (!parse_u64_strict(tokens[1], &seq) || seq == 0) {
            if (g_state.connected) send_error(0);
            return REPLICA_ERROR;
        }
        if (!is_valid_key(tokens[2])) {
            if (g_state.connected) send_error(seq);
            return REPLICA_ERROR;
        }
#ifdef MINIDB_HAS_DELETE
        return apply_delete_internal(seq, tokens[2]);
#else
        if (g_state.connected) send_error(seq);
        return REPLICA_ERROR;
#endif
    }

    if (g_state.connected) send_error(0);
    return REPLICA_ERROR;
}

#ifdef MINIDB_USE_NETWORK

/* Streams exact byte count from TCP socket into g_state.snap_file */
static int receive_snapshot_stream(uint64_t expected_seq, uint64_t expected_bytes) {
    /* Close connection on bad declared length so unread bytes cannot desync stream */
    if (expected_bytes == 0 || expected_bytes > REPLICA_MAX_SNAPSHOT_BYTES) {
        send_error(expected_seq);
        if (g_state.connected) {
            network_close(g_state.sock);
            g_state.sock = NET_INVALID_SOCKET;
            g_state.connected = 0;
        }
        return REPLICA_ERROR;
    }

    char tmp_path[TMP_PATH_MAX];
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_state.snap_file);
    if (tn < 0 || (size_t)tn >= sizeof(tmp_path)) {
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

    char chunk_buf[4096];
    uint64_t remaining = expected_bytes;

    while (remaining > 0) {
        size_t to_read = (remaining > sizeof(chunk_buf)) ? sizeof(chunk_buf) : (size_t)remaining;
#ifdef _WIN32
        int n = recv(g_state.sock, chunk_buf, (int)to_read, 0);
        if (n < 0 && WSAGetLastError() == WSAEINTR) continue;
#else
        ssize_t n = recv(g_state.sock, chunk_buf, to_read, 0);
        if (n < 0 && errno == EINTR) continue;
#endif
        if (n <= 0) {
            fclose(fp);
            remove(tmp_path);
            network_close(g_state.sock);
            g_state.sock = NET_INVALID_SOCKET;
            g_state.connected = 0;
            return REPLICA_ERROR;
        }
        if (fwrite(chunk_buf, 1, (size_t)n, fp) != (size_t)n) {
            fclose(fp);
            remove(tmp_path);
            send_error(expected_seq);
            return REPLICA_ERROR;
        }
        remaining -= (uint64_t)n;
    }

    if (sync_file(fp) != 0 || fclose(fp) != 0) {
        remove(tmp_path);
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

    /* Confirm trailing "SNAPSHOT_END <expected_seq>" line */
    char end_line[PROTO_LINE_MAX];
    if (network_receive_line(g_state.sock, end_line, sizeof(end_line)) <= 0) {
        remove(tmp_path);
        network_close(g_state.sock);
        g_state.sock = NET_INVALID_SOCKET;
        g_state.connected = 0;
        return REPLICA_ERROR;
    }

    if (has_cr_or_lf(end_line)) {
        remove(tmp_path);
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

    char *tokens[3];
    uint64_t end_seq = 0;
    if (split_tokens(end_line, tokens, 3) != 2 ||
        strcmp(tokens[0], "SNAPSHOT_END") != 0 ||
        !parse_u64_strict(tokens[1], &end_seq) ||
        end_seq != expected_seq) {
        remove(tmp_path);
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

    /* Verify integrity and matching SEQUENCE header */
    uint64_t file_seq = 0;
    if (snapshot_validate(tmp_path) != 0 ||
        snapshot_get_sequence(tmp_path, &file_seq) != 0 ||
        file_seq != expected_seq) {
        remove(tmp_path);
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

#ifdef _WIN32
    remove(g_state.snap_file);
#endif
    if (rename(tmp_path, g_state.snap_file) != 0) {
        remove(tmp_path);
        send_error(expected_seq);
        return REPLICA_ERROR;
    }

    if (replica_restore_snapshot(g_state.snap_file) != REPLICA_OK) {
        if (g_state.connected) send_error(expected_seq);
        return REPLICA_ERROR;
    }
    return REPLICA_OK;
}

int replica_process_next_message(void) {
    if (!g_state.initialized || !g_state.connected) {
        return REPLICA_ERROR;
    }

    char line[PROTO_CMD_MAX];
    if (network_receive_line(g_state.sock, line, sizeof(line)) <= 0) {
        network_close(g_state.sock);
        g_state.sock = NET_INVALID_SOCKET;
        g_state.connected = 0;
        return REPLICA_ERROR;
    }

    if (has_cr_or_lf(line)) {
        send_error(0);
        return REPLICA_ERROR;
    }

    char copy[PROTO_CMD_MAX];
    size_t len = strlen(line);
    if (len >= sizeof(copy)) {
        send_error(0);
        return REPLICA_ERROR;
    }
    memcpy(copy, line, len + 1);

    char *tokens[4];
    int ntok = split_tokens(copy, tokens, 4);
    if (ntok == 3 && strcmp(tokens[0], "SNAPSHOT_BEGIN") == 0) {
        uint64_t seq = 0, byte_count = 0;
        if (!parse_u64_strict(tokens[1], &seq)) {
            send_error(0);
            return REPLICA_ERROR;
        }
        if (!parse_u64_strict(tokens[2], &byte_count)) {
            send_error(seq);
            return REPLICA_ERROR;
        }
        return receive_snapshot_stream(seq, byte_count);
    }

    return replica_handle_command(line);
}

#endif