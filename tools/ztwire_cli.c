/*
 * ztwire CLI — тонкая обёртка над библиотекой (src/ztwire_lib.c, рефакторинг
 * 7.12 R2: вся логика в lib, здесь только флаги и потоки).
 *
 * Режимы:
 *   ztwire encode [--dialect=rfc|py]   спец-числа -> маркеры "@zt:..."
 *   ztwire decode [--target=rfc|py] [--check] [--downgrade]
 *                                      маркеры -> значения/литералы носителя
 *   ztwire inventory [--json]          спец-значения в потоке (диагностика)
 *
 * Exit-коды (контракт для CI): 0 — чисто; 1 — ошибка использования/синтаксиса;
 * 2 — decode-отказ; 3 — inventory/check: найдены спец-значения.
 */
#include <stdio.h>
#include <string.h>

#include "ztwire.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: ztwire encode|decode|inventory [--dialect=rfc|py] [--target=rfc|py] [--check] [--downgrade] [--json] [--version]\n", stderr);
        return 1;
    }
    if (!strcmp(argv[1], "--version")) {
        printf("ztwire spec v%d\n", ZTWIRE_SPEC_VERSION);
        return 0;
    }
    const char *mode = argv[1];
    ztwire_opts o = {0, 0, 0};
    int dry = 0, json_out = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--dialect=py")) o.dialect_py = 1;
        else if (!strcmp(argv[i], "--dialect=rfc")) o.dialect_py = 0;
        else if (!strcmp(argv[i], "--target=py")) o.target_py = 1;
        else if (!strcmp(argv[i], "--target=rfc")) o.target_py = 0;
        else if (!strcmp(argv[i], "--downgrade")) o.downgrade = 1;
        else if (!strcmp(argv[i], "--check")) dry = 1;
        else if (!strcmp(argv[i], "--json")) json_out = 1;
        else if (!strcmp(argv[i], "--version")) {
            printf("ztwire spec v%d\n", ZTWIRE_SPEC_VERSION);
            return 0;
        }
        else { fprintf(stderr, "ztwire: unknown flag %s\n", argv[i]); return 1; }
    }
    FILE *in = stdin;
    FILE *out = dry ? fopen("/dev/null", "w") : stdout;
    if (!out) { perror("ztwire"); return 1; }

    int rc;
    if (!strcmp(mode, "encode")) {
        rc = ztwire_encode(in, out, &o);
    }
    else if (!strcmp(mode, "decode")) {
        rc = ztwire_decode(in, out, &o, dry);
    }
    else if (!strcmp(mode, "inventory")) {
        rc = ztwire_inventory(in, out, json_out);
    }
    else {
        fprintf(stderr, "ztwire: unknown mode '%s'\n", mode);
        if (dry) fclose(out);
        return 1;
    }

    if (dry) fclose(out);
    return rc;
}
