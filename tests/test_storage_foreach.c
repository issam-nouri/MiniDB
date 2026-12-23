#include "../src/storage.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Verifier chaque cle et sa valeur */
static int check(
    const char *key,
    int value,
    void *context
)
{
    int *count = context;

    if (*count == 0)
    {
        assert(strcmp(key, "Alice") == 0);
        assert(value == 500);
    }
    else
    {
        assert(*count == 1);
        assert(strcmp(key, "Bob") == 0);
        assert(value == 200);
    }

    (*count)++;

    return 1;
}

int main(void)
{
    int count = 0;

    /* Initialisation */
    assert(storage_init(STORAGE_BTREE));

    /* Insertion des donnees */
    assert(storage_set("Alice", 100));
    assert(storage_set("Bob", 200));
    assert(storage_set("Alice", 500));

    /* Parcours des donnees */
    assert(storage_foreach(check, &count));

    /* Seulement deux cles distinctes */
    assert(count == 2);

    storage_close();

    puts("STORAGE FOREACH OK");

    return 0;
}