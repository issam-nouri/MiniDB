#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "replication_log.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static FILE *journal;
static uint64_t last_sequence;

static int valid_key(const char *key)
{
    if (!key || !*key || strlen(key) >= REPLICATION_KEY_SIZE)
        return 0;
    for (const unsigned char *p = (const unsigned char *)key; *p; ++p)
        if (*p <= 32 || *p == 127)
            return 0;
    return 1;
}

/* Comparer au format canonique evite les trous, doublons et depassements. */
static int parse(char *line, uint64_t expected, char **key, int *value)
{
    char prefix[32];
    int n = snprintf(prefix, sizeof prefix, "%" PRIu64 " SET ", expected);
    if (n < 0 || (size_t)n >= sizeof prefix || strncmp(line, prefix, (size_t)n))
        return 0;

    *key = line + n;
    char *sep = strchr(*key, ' ');
    if (!sep)
        return 0;
    *sep = '\0';
    if (!valid_key(*key))
        return 0;

    char *end;
    errno = 0;
    long number = strtol(sep + 1, &end, 10);
    if (errno || end == sep + 1 || *end || number < INT_MIN || number > INT_MAX)
        return 0;
    *value = (int)number;
    return 1;
}

/* Lire chaque ligne complete. Une fin tronquee bloque l'ouverture sans
   modifier le fichier. En mode replay, transmettre uniquement le suffixe. */
static int scan(uint64_t first, ReplicationVisitor visit, void *ctx, uint64_t *count)
{
    if (fseek(journal, 0, SEEK_SET) != 0)
        return 0;
    char line[128];
    size_t used = 0;
    *count = 0;
    int ch;
    while ((ch = fgetc(journal)) != EOF) {
        if (ch != '\n') {
            if (ch == 0 || used == sizeof line - 1)
                return 0;
            line[used++] = (char)ch;
            continue;
        }
        line[used] = '\0';
        used = 0;
        char *key;
        int value;
        if (*count == UINT64_MAX || !parse(line, *count + 1, &key, &value))
            return 0;
        ++*count;
        if (visit && *count >= first && !visit(*count, key, value, ctx))
            return 0;
    }
    return !ferror(journal) && used == 0;
}

int replication_log_init(const char *path)
{
    if (journal || !path || !*path)
        return 0;
    journal = fopen(path, "a+b");
    if (!journal)
        return 0;

    uint64_t count;
    if (!scan(1, NULL, NULL, &count)) {
        replication_log_close();
        return 0;
    }
    last_sequence = count;
    return 1;
}

uint64_t replication_log_last_sequence(void)
{
    return last_sequence;
}

static int sync_file(void)
{
    if (fflush(journal) != 0)
        return 0;
#ifdef _WIN32
    return _commit(_fileno(journal)) == 0;
#else
    return fsync(fileno(journal)) == 0;
#endif
}

int replication_log_append(const char *key, int value)
{
    if (!journal || !valid_key(key) || last_sequence == UINT64_MAX)
        return 0;

    uint64_t next = last_sequence + 1;
    if (fseek(journal, 0, SEEK_END) != 0 ||
        fprintf(journal, "%" PRIu64 " SET %s %d\n", next, key, value) < 0 ||
        !sync_file()) {
        /* Resultat incertain : relire le fichier avant toute autre ecriture. */
        replication_log_close();
        return 0;
    }
    last_sequence = next;
    return 1;
}

int replication_log_replay(uint64_t first, ReplicationVisitor visit, void *context)
{
    uint64_t count;
    return journal && first && visit && scan(first, visit, context, &count)
        && count == last_sequence;
}

int replication_log_close(void)
{
    int ok = !journal || fclose(journal) == 0;
    journal = NULL;
    last_sequence = 0;
    return ok;
}
