#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "storage.h"

/* Convertir une chaîne en majuscules */
void to_uppercase(char *str)
{
    while (*str != '\0')
    {
        *str = (char)toupper((unsigned char)*str);
        str++;
    }
}

int main(int argc, char **argv)
{
    char input[100];
    char operation[16];
    char key[50];
    int value;


    StorageMode mode = STORAGE_BTREE;

    if (argc == 2 && strcmp(argv[1], "ram") == 0)
    {
        mode = STORAGE_BTREE_RAM;
    }else if (argc == 2 && strcmp(argv[1], "lsm") == 0){
        mode = STORAGE_LSM;
    }else if (argc > 2 ||
            (argc == 2 && strcmp(argv[1], "disk") != 0))
    {
        fprintf(stderr, "Usage: %s [disk|ram|lsm]\n", argv[0]);
        return 1;
    }

    if (!storage_init(mode))
    {
        printf("Erreur : impossible d'initialiser MiniDB.\n");
        return 1;
    }

    if (mode == STORAGE_BTREE_RAM)
        printf("MiniDB RAM (volatile)\n");
    else if (mode == STORAGE_LSM)
        printf("MiniDB LSM-Tree\n");
    else
        printf("MiniDB Disk\n");
    while (1)
    {
        printf("MiniDB> ");

        if (fgets(input, sizeof(input), stdin) == NULL)
        {
            break;
        }

        if (sscanf(input, "%15s", operation) != 1)
        {
            continue;
        }

        to_uppercase(operation);

        /* ================= SET ================= */

        if (strcmp(operation, "SET") == 0)
        {
            if (sscanf(input, "%15s %49s %d",
                       operation, key, &value) == 3)
            {
                if (storage_set(key, value))
                {
                    printf("OK: %s = %d\n", key, value);
                }
                else
                {
                    printf("Error: failed to store data\n");
                }
            }
            else
            {
                printf("Usage: SET <key> <value>\n");
            }
        }

        /* ================= GET ================= */

        else if (strcmp(operation, "GET") == 0)
        {
            if (sscanf(input, "%15s %49s",
                       operation, key) == 2)
            {
                int result;

                if (storage_get(key, &result))
                {
                    printf("%s = %d\n", key, result);
                }
                else
                {
                    printf("Key not found: %s\n", key);
                }
            }
            else
            {
                printf("Usage: GET <key>\n");
            }
        }
        /* ================= DELETE ================= */
        else if (strcmp(operation, "DELETE") == 0){
            char extra;

            if (mode != STORAGE_LSM)
            {
                printf("DELETE is only available in LSM-Tree mode\n");
            }
            else if (sscanf(input, "%15s %49s %c", operation, key, &extra) == 2)
            {
                if (storage_delete(key))
                {
                    printf("OK: %s deleted\n", key);
                }
                else
                {
                    printf("Error: failed to delete key\n");
                }
            }
            else
            {
                printf("Usage: DELETE <key>\n");
            }
        }
        /* ================= EXIT ================= */

        else if (strcmp(operation, "EXIT") == 0)
        {
            break;
        }
        else
        {
            printf("Unknown command\n");
        }
    }

    /* Libérer les ressources */
    storage_close();

    printf("MiniDB closed.\n");

    return 0;
}
