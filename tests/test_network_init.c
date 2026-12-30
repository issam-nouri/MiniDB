#include "network.h"
#include <stdio.h>
#include <assert.h>

int main(void)
{
    /* Initialiser le reseau */
    assert(network_init() == 0);

    /* Tester la fermeture d'une socket invalide */
    network_close(NET_INVALID_SOCKET);

    /* Liberer les ressources */
    network_cleanup();

    /* Verifier la reinitialisation */
    assert(network_init() == 0);
    network_cleanup();

    printf("Tous les tests d'initialisation du reseau sont passes.\n");

    return 0;
}