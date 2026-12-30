
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "btree_disk.h"

#define TEST_FILE "data/index_test.btree"

int main(void)
{
    // 1. Créer un fichier de test
    FILE *file = fopen(TEST_FILE, "wb");

    if (file == NULL)
    {
        perror("Creation du fichier de test");
        return 1;
    }

    unsigned char page[BTREE_PAGE_SIZE];

    // 2. Écrire quatre pages de test
    for (uint32_t i = 0; i < 4; i++)
    {
        memset(page, 0, sizeof(page));

        if (i == 0)
            snprintf((char *)page,
                     sizeof(page), "root_page=3");

        else if (i == 3)
            snprintf((char *)page,
                     sizeof(page), "Bob");

        else
            snprintf((char *)page,
                     sizeof(page), "Page %u", i);

        if (fwrite(page, 1, sizeof(page), file)
            != sizeof(page))
        {
            fclose(file);
            return 1;
        }
    }

    if (fclose(file) != 0)
        return 1;

    // 3. Lire la page 0
    unsigned char buffer[BTREE_PAGE_SIZE];
    uint32_t root_page;

    if (!btree_disk_read_page(TEST_FILE, 0, buffer) ||
        sscanf((char *)buffer,
               "root_page=%u", &root_page) != 1)
    {
        printf("ERREUR : lecture de l'en-tete\n");
        return 1;
    }

    // 4. Lire la page racine
    if (!btree_disk_read_page(
            TEST_FILE, root_page, buffer))
    {
        printf("ERREUR : lecture de la racine\n");
        return 1;
    }

    printf("Racine : page %u, contenu = %s\n",
           root_page, buffer);

    // 5. Vérifier le résultat
    if (strcmp((char *)buffer, "Bob") != 0 ||
        btree_disk_read_page(TEST_FILE, 4, buffer))
    {
        printf("ERREUR : verification echouee\n");
        return 1;
    }

    printf("TEST OK : lecture des pages correcte.\n");

    return 0;
}
