#include "storage_btree.h"

#include <assert.h>
#include <stdio.h>
#include <errno.h>

static int absent(const char *path)
{
    FILE *f = fopen(path, "rb");

    if (!f)
        return errno == ENOENT;

    fclose(f);
    return 0;
}

int main(void)
{
    // Protection des donnees existantes
    if (!absent("data/data.log") ||
        !absent("data/index.btree") ||
        !absent("data/index.btree.tmp"))
    {
        puts("Utiliser un dossier de test vide.");
        return 1;
    }

    int value;

    // Test 1 : Initialisation
    assert(storage_btree_init());

    // Test 2 : Insertion de 100 cles
    for (int i = 0; i < 100; i++)
    {
        char key[16];

        snprintf(key, sizeof(key), "key%03d", i);

        assert(storage_btree_set(key, i));
    }

    // Test 3 : Mise a jour
    assert(storage_btree_set("key025", -90));

    // Test 4 : Redemarrage
    storage_btree_close();

    assert(storage_btree_init());

    assert(storage_btree_get("key025", &value));
    assert(value == -90);

    storage_btree_close();

    // Test 5 : Reconstruction de l'index de test
    assert(remove("data/index.btree") == 0);

    assert(storage_btree_init());

    // Test 6 : Verification des 100 cles
    for (int i = 0; i < 100; i++)
    {
        char key[16];

        snprintf(key, sizeof(key), "key%03d", i);

        assert(storage_btree_get(key, &value));

        if (i == 25)
            assert(value == -90);
        else
            assert(value == i);
    }

    // Test 7 : Cle inexistante
    assert(!storage_btree_get("absente", &value));

    storage_btree_close();

    // Test 8 : Journal invalide
    assert(remove("data/index.btree") == 0);

    FILE *log = fopen("data/data.log", "ab");

    assert(log != NULL);

    assert(fputs(
        "erreur 9999999999999999999999999999\n",
        log
    ) >= 0);

    assert(fclose(log) == 0);

    assert(!storage_btree_init());

    assert(absent("data/index.btree"));
    assert(absent("data/index.btree.tmp"));

    printf("Tous les tests du stockage disque sont passes.\n");

    return 0;
}