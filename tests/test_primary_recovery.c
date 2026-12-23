#include <assert.h>
#include <stdio.h>

#include "../src/replication.h"
#include "../src/replication_log.h"
#include "../src/storage.h"

/* Recuperer la taille de data.log */
static long log_size(void)
{
    FILE *f = fopen("data/data.log", "rb");

    assert(f && fseek(f, 0, SEEK_END) == 0);

    long size = ftell(f);

    assert(size >= 0);

    fclose(f);

    return size;
}

int main(void)
{
    int value;

    /* Initialisation */
    assert(storage_init(STORAGE_BTREE));
    assert(replication_init());

    assert(replication_log_last_sequence() == 0);

    /* Insertion normale */
    assert(replication_set("Alice", 100));

    /* Simulation d'une panne :
       operation journalisee mais non appliquee */
    assert(replication_log_append("Alice", 500));

    /* Le stockage contient encore 100 */
    assert(storage_get("Alice", &value)
           && value == 100);

    replication_close();
    storage_close();

    /* Simulation de deux redemarrages */
    long size = 0;

    for (int i = 0; i < 2; i++)
    {
        assert(storage_init(STORAGE_BTREE));

        assert(replication_init());

        /* Alice doit maintenant valoir 500 */
        assert(storage_get("Alice", &value)
               && value == 500);

        /* Le journal conserve sa sequence */
        assert(replication_log_last_sequence() == 2);

        /* Verifier l'absence d'ecritures
           inutiles au deuxieme redemarrage */
        if (i == 0)
            size = log_size();
        else
            assert(log_size() == size);

        replication_close();
        storage_close();
    }

    puts("PRIMARY RECOVERY OK");

    return 0;
}