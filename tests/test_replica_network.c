#include "../src/network.h"
#include "../src/replica.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * MOCK STORAGE (MiniDB convention: 1 = success, 0 = failure)
 * ========================================================================== */

typedef struct {
    char key[REPLICA_MAX_KEY_LEN + 1];
    int  value;
} MockItem;

static MockItem mock_db[128];
static size_t   mock_count = 0;

int storage_clear(void) {
    mock_count = 0;
    return 1;
}

int storage_set(const char *key, int value) {
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            mock_db[i].value = value;
            return 1;
        }
    }
    if (mock_count >= 128) return 0;
    strncpy(mock_db[mock_count].key, key, sizeof(mock_db[mock_count].key) - 1);
    mock_db[mock_count].key[sizeof(mock_db[mock_count].key) - 1] = '\0';
    mock_db[mock_count].value = value;
    mock_count++;
    return 1;
}

int storage_foreach(int (*visit)(const char *key, int value, void *context), void *context) {
    for (size_t i = 0; i < mock_count; i++) {
        if (visit(mock_db[i].key, mock_db[i].value, context) != 1) {
            return 0;
        }
    }
    return 1;
}

static int mock_get(const char *key, int *out_val) {
    for (size_t i = 0; i < mock_count; i++) {
        if (strcmp(mock_db[i].key, key) == 0) {
            *out_val = mock_db[i].value;
            return 1;
        }
    }
    return 0;
}

static void cleanup_files(void) {
    remove("replica_1.state");
    remove("replica_1.state.tmp");
    remove("replica_1.snap");
    remove("replica_1.snap.tmp");
}

/* ============================================================================
 * FAKE PRIMARY SERVER THREAD (uses real network.c)
 * ========================================================================== */

static const char VALID_SNAP_100[] =
    "MINIDB_SNAPSHOT_V1\n"
    "SEQUENCE 100\n"
    "COUNT 2\n"
    "SnapA 111\n"
    "SnapB -222\n";

static const char CORRUPT_SNAP_200[] =
    "MINIDB_SNAPSHOT_V1\n"
    "SEQUENCE 200\n"
    "COUNT 3\n"
    "Bad 1\n";

static const char VALID_SNAP_400[] =
    "MINIDB_SNAPSHOT_V1\n"
    "SEQUENCE 400\n"
    "COUNT 1\n"
    "Temp 7\n";

typedef struct {
    NetSocket  server;
    int        result;
    const char *fail_step;
    char       got[256];
} ServerCtx;

static int send_str(NetSocket sock, const char *s) {
    return (network_send_all(sock, s, strlen(s)) == 0) ? 0 : -1;
}

static int expect_line(NetSocket sock, const char *expected, ServerCtx *ctx, const char *step) {
    ctx->got[0] = '\0';
    int n = network_receive_line(sock, ctx->got, sizeof(ctx->got));
    if (n <= 0 || strcmp(ctx->got, expected) != 0) {
        ctx->fail_step = step;
        return -1;
    }
    return 0;
}

static int send_snap_begin(NetSocket sock, uint64_t seq, uint64_t bytes) {
    char hdr[128];
    int n = snprintf(hdr, sizeof(hdr), "SNAPSHOT_BEGIN %" PRIu64 " %" PRIu64 "\n", seq, bytes);
    if (n < 0 || (size_t)n >= sizeof(hdr)) return -1;
    return network_send_all(sock, hdr, (size_t)n);
}

static int run_fake_primary(ServerCtx *ctx) {
    /* --- Connection 1: initial sync, protocol rules, fragmented snapshot --- */
    NetSocket client = network_accept(ctx->server);
    if (client == NET_INVALID_SOCKET) {
        ctx->fail_step = "accept connection 1";
        return -1;
    }
    (void)network_set_timeout(client, 5000);

    if (expect_line(client, "HELLO R1 0", ctx, "HELLO R1 0") != 0) goto fail_c1;

    if (send_str(client, "PING\n") != 0) { ctx->fail_step = "send PING"; goto fail_c1; }
    if (expect_line(client, "PONG", ctx, "PONG") != 0) goto fail_c1;

    if (send_str(client, "SET 1 Alice 100\n") != 0) { ctx->fail_step = "send SET 1"; goto fail_c1; }
    if (expect_line(client, "ACK 1", ctx, "ACK 1") != 0) goto fail_c1;

    if (send_str(client, "SET 2 Bob 200\n") != 0) { ctx->fail_step = "send SET 2"; goto fail_c1; }
    if (expect_line(client, "ACK 2", ctx, "ACK 2") != 0) goto fail_c1;

    /* Duplicate (== last_seq): must resend ACK 2 */
    if (send_str(client, "SET 2 Bob 999\n") != 0) { ctx->fail_step = "send dup SET 2"; goto fail_c1; }
    if (expect_line(client, "ACK 2", ctx, "resend ACK 2") != 0) goto fail_c1;

    /* Older (< last_seq): ignored silently, then gap (> last_seq + 1) triggers SYNC 3 */
    if (send_str(client, "SET 1 Alice 999\n") != 0) { ctx->fail_step = "send old SET 1"; goto fail_c1; }
    if (send_str(client, "SET 5 Eve 500\n") != 0) { ctx->fail_step = "send gap SET 5"; goto fail_c1; }
    if (expect_line(client, "SYNC 3", ctx, "SYNC 3") != 0) goto fail_c1;

    /* Malformed command with valid seq -> ERROR 3 */
    if (send_str(client, "SET 3 BadKey not_a_num\n") != 0) { ctx->fail_step = "send bad SET 3"; goto fail_c1; }
    if (expect_line(client, "ERROR 3", ctx, "ERROR 3") != 0) goto fail_c1;

    /* CRLF line ending (Windows Primary -> Ubuntu/Windows Replica) */
    if (send_str(client, "SET 3 Alice 500\r\n") != 0) { ctx->fail_step = "send CRLF SET 3"; goto fail_c1; }
    if (expect_line(client, "ACK 3", ctx, "ACK 3") != 0) goto fail_c1;

    /* Valid snapshot 100 sent in 3 fragmented TCP chunks */
    {
        size_t total = sizeof(VALID_SNAP_100) - 1;
        if (send_snap_begin(client, 100, (uint64_t)total) != 0 ||
            network_send_all(client, VALID_SNAP_100, 15) != 0 ||
            network_send_all(client, VALID_SNAP_100 + 15, 20) != 0 ||
            network_send_all(client, VALID_SNAP_100 + 35, total - 35) != 0 ||
            send_str(client, "SNAPSHOT_END 100\n") != 0) {
            ctx->fail_step = "send valid snapshot 100";
            goto fail_c1;
        }
        if (expect_line(client, "ACK 100", ctx, "ACK 100") != 0) goto fail_c1;
    }

    /* Post-snapshot replay */
    if (send_str(client, "SET 101 Charlie 300\n") != 0) { ctx->fail_step = "send SET 101"; goto fail_c1; }
    if (expect_line(client, "ACK 101", ctx, "ACK 101") != 0) goto fail_c1;

    /* Corrupt (truncated) snapshot 200 -> ERROR 200 without hurting state */
    {
        size_t total = sizeof(CORRUPT_SNAP_200) - 1;
        if (send_snap_begin(client, 200, (uint64_t)total) != 0 ||
            network_send_all(client, CORRUPT_SNAP_200, total) != 0 ||
            send_str(client, "SNAPSHOT_END 200\n") != 0) {
            ctx->fail_step = "send corrupt snapshot 200";
            goto fail_c1;
        }
        if (expect_line(client, "ERROR 200", ctx, "ERROR 200") != 0) goto fail_c1;
    }

    /* Oversized snapshot header -> ERROR 300 and Replica disconnects cleanly */
    if (send_snap_begin(client, 300, 999999999ULL) != 0) {
        ctx->fail_step = "send oversized SNAPSHOT_BEGIN 300";
        goto fail_c1;
    }
    if (expect_line(client, "ERROR 300", ctx, "ERROR 300") != 0) goto fail_c1;
    network_close(client);

    /* --- Connection 2: reconnect resumes at persisted sequence 101 --- */
    client = network_accept(ctx->server);
    if (client == NET_INVALID_SOCKET) {
        ctx->fail_step = "accept connection 2";
        return -1;
    }
    (void)network_set_timeout(client, 5000);

    if (expect_line(client, "HELLO R1 101", ctx, "HELLO R1 101") != 0) goto fail_c1;

    if (send_str(client, "SET 102 Final 999\n") != 0) { ctx->fail_step = "send SET 102"; goto fail_c1; }
    if (expect_line(client, "ACK 102", ctx, "ACK 102") != 0) goto fail_c1;

    /* Mismatched SNAPSHOT_END -> ERROR 400 without replacing state */
    {
        size_t total = sizeof(VALID_SNAP_400) - 1;
        if (send_snap_begin(client, 400, (uint64_t)total) != 0 ||
            network_send_all(client, VALID_SNAP_400, total) != 0 ||
            send_str(client, "SNAPSHOT_END 999\n") != 0) {
            ctx->fail_step = "send mismatched snapshot 400";
            goto fail_c1;
        }
        if (expect_line(client, "ERROR 400", ctx, "ERROR 400") != 0) goto fail_c1;
    }

    network_close(client);
    return 0;

fail_c1:
    network_close(client);
    return -1;
}

#ifdef _WIN32
static DWORD WINAPI server_thread_fn(LPVOID arg) {
    ServerCtx *ctx = (ServerCtx *)arg;
    ctx->result = run_fake_primary(ctx);
    return 0;
}
#else
static void *server_thread_fn(void *arg) {
    ServerCtx *ctx = (ServerCtx *)arg;
    ctx->result = run_fake_primary(ctx);
    return NULL;
}
#endif

/* ============================================================================
 * MAIN TEST
 * ========================================================================== */

int main(void) {
    cleanup_files();
    assert(storage_clear() == 1);
    assert(network_init() == 0);

    NetSocket server = NET_INVALID_SOCKET;
    int port = 0;
    for (int candidate = 5541; candidate <= 5560; candidate++) {
        server = network_create_server(candidate);
        if (server != NET_INVALID_SOCKET) {
            port = candidate;
            break;
        }
    }
    assert(server != NET_INVALID_SOCKET);

    ServerCtx ctx = { server, -1, NULL, "" };

#ifdef _WIN32
    HANDLE th = CreateThread(NULL, 0, server_thread_fn, &ctx, 0, NULL);
    assert(th != NULL);
#else
    pthread_t th;
    assert(pthread_create(&th, NULL, server_thread_fn, &ctx) == 0);
#endif

    /* Connection 1 */
    assert(replica_init(1) == REPLICA_OK);
    assert(replica_connect("127.0.0.1", port) == REPLICA_OK);

    assert(replica_process_next_message() == REPLICA_OK);               /* PING */
    assert(replica_process_next_message() == REPLICA_OK);               /* SET 1 Alice 100 */
    assert(replica_process_next_message() == REPLICA_OK);               /* SET 2 Bob 200 */
    assert(replica_process_next_message() == REPLICA_RESEND_ACK);       /* dup SET 2 */
    assert(replica_process_next_message() == REPLICA_ALREADY_APPLIED);  /* old SET 1 */
    assert(replica_process_next_message() == REPLICA_GAP_DETECTED);     /* gap SET 5 */
    assert(replica_process_next_message() == REPLICA_ERROR);            /* malformed SET 3 */
    assert(replica_process_next_message() == REPLICA_OK);               /* CRLF SET 3 Alice 500 */
    assert(replica_last_sequence() == 3);

    int val = 0;
    assert(mock_count == 2);
    assert(mock_get("Alice", &val) == 1 && val == 500);
    assert(mock_get("Bob", &val) == 1 && val == 200);

    assert(replica_process_next_message() == REPLICA_OK);               /* snapshot 100 */
    assert(replica_last_sequence() == 100);
    assert(mock_count == 2);
    assert(mock_get("Alice", &val) == 0);
    assert(mock_get("SnapA", &val) == 1 && val == 111);
    assert(mock_get("SnapB", &val) == 1 && val == -222);

    assert(replica_process_next_message() == REPLICA_OK);               /* SET 101 Charlie 300 */
    assert(replica_last_sequence() == 101);

    assert(replica_process_next_message() == REPLICA_ERROR);            /* corrupt snapshot 200 */
    assert(replica_last_sequence() == 101);
    assert(mock_count == 3);

    assert(replica_process_next_message() == REPLICA_ERROR);            /* oversized header 300 */
    assert(replica_last_sequence() == 101);

    /* Connection 2: reconnect resumes cleanly at seq 101 */
    assert(replica_connect("127.0.0.1", port) == REPLICA_OK);
    assert(replica_process_next_message() == REPLICA_OK);               /* SET 102 Final 999 */
    assert(replica_last_sequence() == 102);

    assert(replica_process_next_message() == REPLICA_ERROR);            /* mismatched SNAPSHOT_END */
    assert(replica_last_sequence() == 102);
    assert(mock_count == 4);
    assert(mock_get("Final", &val) == 1 && val == 999);

    replica_close();

#ifdef _WIN32
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
#else
    pthread_join(th, NULL);
#endif

    network_close(server);
    network_cleanup();

    if (ctx.result != 0) {
        fprintf(stderr, "[FAIL] Server step '%s' failed (got '%s')\n",
                ctx.fail_step ? ctx.fail_step : "unknown", ctx.got);
        cleanup_files();
        return 1;
    }

    cleanup_files();
    printf("[PASS] All replica + snapshot + real network.c loopback tests passed!\n");
    return 0;
}