#ifdef NDEBUG
#error "Compiler ce test sans -DNDEBUG"
#endif
#include "replication_log.h"
#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define TEST_PATH "test_replication_log.tmp"

static int check_entry(uint64_t seq, const char *key, int value, void *ctx)
{
    uint64_t *expected = ctx;
    assert(seq == *expected);
    ++*expected;
    assert(strcmp(key, seq == 2 ? "Bob" : "Alice") == 0);
    assert(value == (seq == 1 ? 100 : seq == 2 ? 200 : seq == 3 ? 500 : (int)seq));
    if (seq <= 3)
        printf("%" PRIu64 " SET %s %d\n", seq, key, value);
    return 1;
}

static void reject(const char *text)
{
    FILE *f = fopen(TEST_PATH, "wb");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
    assert(!replication_log_init(TEST_PATH));
    f = fopen(TEST_PATH, "rb");
    char buf[256] = {0};
    assert(f && fread(buf, 1, sizeof buf, f) == strlen(text));
    assert(strcmp(buf, text) == 0 && fclose(f) == 0);
}

int main(void)
{
    /* Creation exclusive : ne jamais ecraser un fichier existant. */
    FILE *f = fopen(TEST_PATH, "wbx");
    if (!f) {
        fprintf(stderr, "Creation impossible : " TEST_PATH " (deja present ?)\n");
        return 1;
    }
    assert(fclose(f) == 0);
    assert(!replication_log_append("Alice", 42));
    assert(replication_log_init(TEST_PATH));
    assert(!replication_log_init(TEST_PATH));
    assert(replication_log_last_sequence() == 0);
    assert(replication_log_append("Alice", 100));
    assert(replication_log_append("Bob", 200));
    assert(replication_log_close());

    assert(replication_log_init(TEST_PATH));
    assert(replication_log_last_sequence() == 2);
    assert(!replication_log_append(NULL, 1));
    assert(!replication_log_append("", 1));
    assert(!replication_log_append("A B", 1));
    assert(!replication_log_append("A\nB", 1));
    assert(replication_log_append("Alice", 500));
    assert(replication_log_last_sequence() == 3);
    uint64_t expected = 1;
    assert(replication_log_replay(1, check_entry, &expected));
    assert(expected == 4);
    for (int i = 4; i <= 1000; ++i)
        assert(replication_log_append("Alice", i));
    assert(replication_log_close());
    assert(replication_log_init(TEST_PATH));
    assert(replication_log_last_sequence() == 1000);
    expected = 901;
    assert(replication_log_replay(901, check_entry, &expected));
    assert(expected == 1001);
    assert(replication_log_replay(1001, check_entry, &expected));
    assert(expected == 1001);
    assert(replication_log_close());
    puts("OK : 1000 SET, reprise et relecture de 901 a 1000.");

    reject("1 SET Alice 4");
    reject("1 SET Alice 4\n3 SET Bob 5\n");
    reject("1 SET Alice 4\n1 SET Bob 5\n");
    reject("1 SET Alice 999999999999999999999999999\n");
    reject("1 GET Alice 4\n");
    assert(remove(TEST_PATH) == 0);
    puts("OK : journaux invalides refuses sans modification.");
    return 0;
}
