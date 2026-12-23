#include "../src/storage.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    StorageMode modes[] = {
        STORAGE_LINEAR,
        STORAGE_HASHMAP,
        STORAGE_BTREE,
        STORAGE_BTREE_RAM
    };

    int v;

    /* Impossible de vider avant initialisation */
    assert(!storage_clear());

    /* Tester les quatre moteurs */
    for (int i = 0; i < 4; i++)
    {
        /* Initialisation */
        assert(storage_init(modes[i]));

        /* Insertion */
        assert(storage_set("Alice", 100));

        /* Reinitialisation */
        assert(storage_clear());

        /* Alice doit avoir disparu */
        assert(!storage_get("Alice", &v));

        /* Nouvelle insertion */
        assert(storage_set("Bob", 200));

        /* Verification */
        assert(storage_get("Bob", &v));
        assert(v == 200);

        storage_close();
    }

    puts("STORAGE CLEAR OK");

    return 0;
}