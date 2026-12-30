#include "storage.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    int value;

    // Test 1 : Initialisation
    assert(storage_init(STORAGE_BTREE_RAM));

    // Test 2 : Double initialisation
    assert(!storage_init(STORAGE_BTREE_RAM));

    // Test 3 : Insertion
    assert(storage_set("Ahmed", 40));

    // Test 4 : Mise a jour
    assert(storage_set("Ahmed", -90));

    // Test 5 : Recherche
    assert(storage_get("Ahmed", &value));
    assert(value == -90);

    // Test 6 : Fermeture
    storage_close();

    assert(!storage_get("Ahmed", &value));

    // Test 7 : Reinitialisation
    assert(storage_init(STORAGE_BTREE_RAM));

    // Test 8 : Verification de la volatilite
    assert(!storage_get("Ahmed", &value));

    storage_close();

    printf("Tous les tests du stockage RAM sont passes.\n");

    return 0;
}
