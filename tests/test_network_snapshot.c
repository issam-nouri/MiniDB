#include "network.h"
#include "snapshot.h"
#include "storage_lsm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Adaptateurs de test en attendant la fusion de la replication. */
int storage_foreach(int (*visit)(const char *, int, void *), void *ctx)
{
    return storage_lsm_foreach(visit, ctx);
}

/* La restauration ne doit pas etre appelee pendant ce test. */
int storage_clear(void) { return 0; }

int main(void)
{
    #ifdef NDEBUG
    #error Assertions requises
    #endif
    assert(storage_lsm_init());
    assert(storage_lsm_set("nabila", 100));
    assert(storage_lsm_set("ali", 20));
    assert(storage_lsm_set("nabila", 500));
    assert(storage_lsm_delete("ali"));
    assert(snapshot_create("source.snap", 4) == 0);
    storage_lsm_close();

    FILE *file = fopen("source.snap", "rb");
    assert(file);
    char data[4096], line[128];
    size_t size = fread(data, 1, sizeof(data), file);
    assert(size > 0 && feof(file) && !ferror(file));
    assert(fclose(file) == 0);

    assert(network_init() == 0);
    NetSocket server = network_create_server(5007);
    assert(server != NET_INVALID_SOCKET);
    NetSocket client = network_connect("127.0.0.1", 5007);
    assert(client != NET_INVALID_SOCKET);
    NetSocket peer = network_accept(server);
    assert(peer != NET_INVALID_SOCKET);
    assert(network_set_timeout(client, 2000) == 0);

    snprintf(line, sizeof(line), "SNAPSHOT_BEGIN 4 %zu\n", size);
    assert(network_send_all(peer, line, strlen(line)) == 0);
    assert(network_send_all(peer, data, size) == 0);
    const char *end = "SNAPSHOT_END 4\n";
    assert(network_send_all(peer, end, strlen(end)) == 0);

    size_t length;
    assert(network_receive_line(client, line, sizeof(line)) > 0);
    assert(sscanf(line, "SNAPSHOT_BEGIN 4 %zu", &length) == 1);
    assert(length == size);
    file = fopen("received.snap", "wb");
    assert(file);
    while (length > 0)
    {
        char block[16];
        int count = length > sizeof(block) ? 16 : (int)length;
        int n = recv(client, block, count, 0);
        assert(n > 0);
        assert(fwrite(block, 1, n, file) == (size_t)n);
        length -= n;
    }
    assert(fclose(file) == 0);
    assert(network_receive_line(client, line, sizeof(line)) > 0);
    assert(strcmp(line, "SNAPSHOT_END 4") == 0);
    assert(snapshot_validate("received.snap") == 0);
    const char *expected = "MINIDB_SNAPSHOT_V1\nSEQUENCE 4\nCOUNT 1\nnabila 500\n";
    assert(size == strlen(expected));
    file = fopen("received.snap", "rb");
    assert(file);
    assert(fread(line, 1, sizeof(line), file) == size);
    assert(memcmp(line, data, size) == 0);
    assert(memcmp(line, expected, size) == 0);
    assert(fclose(file) == 0);

    network_close(peer);
    network_close(client);
    network_close(server);
    network_cleanup();
    puts("Snapshot valide.");
    return 0;
}
