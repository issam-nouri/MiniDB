#include "btree_ram.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char previous[KEY_SIZE];
    size_t visited;
} VisitContext;

static int check_sorted(const char *key, int value, int deleted, void *context)
{
    (void)value;
    (void)deleted;

    VisitContext *check = context;
    if (check->visited > 0 && strcmp(check->previous, key) >= 0)
        return 0;
    strcpy(check->previous, key);
    check->visited++;
    return 1;
}

int main(void)
{
    BTreeRam tree;
    btree_ram_init(&tree);

    int value = 0;
    assert(!btree_ram_get(&tree, "cle000", &value));
    assert(btree_ram_set(&tree, "minimum", INT_MIN));
    assert(btree_ram_get(&tree, "minimum", &value) && value == INT_MIN);
    assert(btree_ram_set(&tree, "maximum", INT_MAX));
    assert(btree_ram_get(&tree, "maximum", &value) && value == INT_MAX);

    for (int i = 0; i < 1000; i++) {
        char key[KEY_SIZE];
        snprintf(key, sizeof(key), "cle%04d", i);
        assert(btree_ram_set(&tree, key, i - 500));
    }
    assert(tree.count == 1002);

    for (int i = 999; i >= 0; i--) {
        char key[KEY_SIZE];
        snprintf(key, sizeof(key), "cle%04d", i);
        assert(btree_ram_get(&tree, key, &value));
        assert(value == i - 500);
    }

    assert(btree_ram_set(&tree, "cle0500", -12345));
    assert(tree.count == 1002);
    assert(btree_ram_get(&tree, "cle0500", &value) && value == -12345);

    VisitContext visited = {{0}, 0};
    assert(btree_ram_foreach_raw(&tree, check_sorted, &visited));
    assert(visited.visited == tree.count);

    btree_ram_free(&tree);
    btree_ram_init(&tree);
    /* Insertion dans un ordre melange, pour tester les splits. */
    for (int i = 0; i < 1000; i++) {
        int n = (i * 997) % 1000;
        char key[KEY_SIZE];
        snprintf(key, sizeof(key), "ordre%04d", n);
        assert(btree_ram_set(&tree, key, n));
    }
    for (int i = 0; i < 1000; i++) {
        char key[KEY_SIZE];
        snprintf(key, sizeof(key), "ordre%04d", i);
        assert(btree_ram_get(&tree, key, &value) && value == i);
    }
    assert(tree.count == 1000);
    btree_ram_free(&tree);
    assert(tree.count == 0);
    assert(tree.nodes == NULL);
    puts("Tous les tests B-Tree RAM sont passes.");
    return 0;
}
