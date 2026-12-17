/* Writes a line to standard output with stdio. */
#include <stdio.h>

/* Prints a greeting and the arguments. */
int main(int argc, char **argv)
{
    printf("hello from Windows CE\n");
    for (int i = 1; i < argc; i++)
        printf("arg %d: %s\n", i, argv[i]);
    return 0;
}
