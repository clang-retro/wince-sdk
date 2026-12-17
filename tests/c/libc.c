/* Checks parts of the C library on Windows CE: files, the current
 * directory, the heap, strings, formatting, floating point and atomics. */
#include <dirent.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

/* Records a failed check. */
static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* Runs the checks and prints PASS when all of them pass. */
int main(void)
{
    char buf[64];

    FILE *f = fopen("libc-test.txt", "w");
    check(f != NULL, "fopen for writing");
    if (f) {
        fprintf(f, "line %d\n", 42);
        fclose(f);
    }
    f = fopen("libc-test.txt", "r");
    check(f != NULL, "fopen for reading");
    if (f) {
        check(fgets(buf, sizeof(buf), f) && !strcmp(buf, "line 42\n"), "fgets");
        fclose(f);
    }
    check(remove("libc-test.txt") == 0, "remove");
    check(getcwd(buf, sizeof(buf)) != NULL && buf[0] == '\\', "getcwd");

    check(mkdir("libc-dir", 0777) == 0, "mkdir");
    check(chdir("libc-dir") == 0, "chdir");
    f = fopen("a.txt", "w");
    check(f != NULL, "fopen in a directory");
    if (f)
        fclose(f);
    check(chdir("..") == 0, "chdir ..");
    struct stat st;
    check(stat("libc-dir/a.txt", &st) == 0 && S_ISREG(st.st_mode), "stat");
    DIR *d = opendir("libc-dir");
    int found = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL)
            found += !strcmp(e->d_name, "a.txt");
        closedir(d);
    }
    check(found == 1, "readdir");
    check(remove("libc-dir/a.txt") == 0 && rmdir("libc-dir") == 0, "rmdir");

    char *p = malloc(1000);
    check(p != NULL, "malloc");
    memset(p, 'x', 1000);
    p = realloc(p, 5000);
    check(p && p[999] == 'x', "realloc");
    free(p);

    snprintf(buf, sizeof(buf), "%.3f %lld %s", 3.14159, 1234567890123LL, "ok");
    check(!strcmp(buf, "3.142 1234567890123 ok"), "snprintf");
    check(fabs(sqrt(2.0) - 1.41421356) < 1e-6, "sqrt");
    check(strtol("-77", NULL, 10) == -77, "strtol");

    atomic_int a = 5;
    atomic_fetch_add(&a, 3);
    int expected = 8;
    check(atomic_compare_exchange_strong(&a, &expected, 1) && a == 1, "atomics");

    printf(failures ? "FAILED\n" : "PASS\n");
    return failures != 0;
}
