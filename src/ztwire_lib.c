/*
 * ztwire_lib — переносящий кодек ztrth: библиотечное ядро (SPEC §8: pure stream
 * functions). Рефакторинг 7.12 (аудит docs/AUDIT_7_12.md, R2): логика вынесена
 * из CLI в библиотеку; CLI (tools/ztwire_cli.c) — тонкая обёртка.
 *
 * Принцип (по слову human:nol0gin): «либо железно работает в обе стороны,
 * либо иногда не работает — нам не надо иногда». Поэтому:
 *   - НЕТ разбора в дерево и НЕТ per-value наблюдения в основном пути:
 *     один проход по байтам, normal-числа идут БАЙТ-В-БАЙТ (написание священно);
 *   - спец-значения IEEE-754 binary64 оборачиваются инертными маркерами-строками;
 *   - невыразимое decode отказывает вслух (exit 2); тихих замен нет;
 *   - классификация ОДНА — ядро ztrth (src/ztrth.c): кодек не держит свою копию.
 *
 * Правки 7.12 (R3-R5, из аудита):
 *   - пробелы между строкой-ключом и ':' сохраняются (раньше тихо съедались);
 *   - py-диалект: унарный '+' перед числом — честный syntax-error (не тихая
 *     потеря знака); добавлены литералы Inf/-Inf (julia/R-полоса, R4);
 *   - read_string: проверка realloc (R3);
 *   - inventory --json несёт "v":ZTWIRE_SPEC_VERSION (R5).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <ctype.h>

#include "ztrth.h"    /* ядро: zt_class_from_bits, zt_nan_payload — одна правда */
#include "ztwire.h"

#define PREFIX "@zt:"
#define ESCAPED_PREFIX "@@zt:"
static const size_t PLEN = 4;
#define MAX_STRING (1u << 20) /* 1 МБ: защита потока от раздувания памяти */

static void die_syntax(const char *msg) {
    fprintf(stderr, "ztwire: syntax: %s\n", msg);
}

/* ---------- вывод маркера по битам (классификация из ядра) ---------- */
static void emit_marker(FILE *out, uint64_t b) {
    zt_class k = zt_class_from_bits(b);
    switch (k) {
        case ZT_POS_ZERO:   fputs("\"" PREFIX "+0\"", out); break; /* не производится encode — грамматика полна */
        case ZT_NEG_ZERO:   fputs("\"" PREFIX "-0\"", out); break;
        case ZT_POS_INF:    fputs("\"" PREFIX "+Inf\"", out); break;
        case ZT_NEG_INF:    fputs("\"" PREFIX "-Inf\"", out); break;
        case ZT_QUIET_NAN:
        case ZT_SIGNAL_NAN: {
            /* NaN со взведённым знаком грамматикой qNaN/sNaN не покрывается:
               честный путь — битовый hex-канал (SPEC_v1 §3) */
            if (b >> 63) { fprintf(out, "\"" PREFIX "hex:%016" PRIx64 "\"", b); break; }
            uint64_t p = zt_nan_payload(b);
            fprintf(out, "\"" PREFIX "%s:%013" PRIx64 "\"",
                    k == ZT_QUIET_NAN ? "qNaN" : "sNaN", p);
            break;
        }
        default: fprintf(out, "\"" PREFIX "hex:%016" PRIx64 "\"", b); break;
    }
}

/* ---------- число-лексер: c0 — первый символ ---------- */
static int lex_number(FILE *in, FILE *out, int c0, int py) {
    char tok[512]; size_t n = 0;
    int c = c0;

    if (py && (c == 'N' || c == 'I' || c == '-' || c == '+')) {
        int neg = 0;
        if (c == '-') { neg = 1; c = getc(in); }
        else if (c == '+') {
            c = getc(in);
            /* JSON не знает унарного '+': честный отказ, не тихая потеря знака (R3) */
            if (c != 'I') { die_syntax("unary '+' before a number is not JSON"); return 1; }
        }
        if (c == 'N') {
            if (getc(in) == 'a' && getc(in) == 'N') {
                /* py-литерал NaN = положительный системный qNaN (не 0.0/0.0:
                   на x86-64 SSE тот даёт -NaN, биты fff8...) */
                emit_marker(out, 0x7FF8000000000000ULL); return 0;
            }
            die_syntax("'N*' is not 'NaN'"); return 1;
        }
        if (c == 'I') {
            /* "Infinity" (python) или короткое "Inf" (julia/R) — R4 */
            if (getc(in) != 'n' || getc(in) != 'f') { die_syntax("'I*' is not 'Inf'/'Infinity'"); return 1; }
            int e1 = getc(in);
            if (e1 == 'i') { /* Infinity */
                if (getc(in)!='n' || getc(in)!='i' || getc(in)!='t' || getc(in)!='y') {
                    die_syntax("'Infi*' is not 'Infinity'"); return 1;
                }
            } else if (e1 != EOF) {
                ungetc(e1, in); /* конец токена после "Inf" */
            }
            uint64_t b = neg ? 0xFFF0000000000000ULL : 0x7FF0000000000000ULL;
            emit_marker(out, b); return 0;
        }
        /* '-' без NaN/Inf: обычное число, вернуть минус и lookahead */
        if (neg || !isdigit(c)) { ungetc(c, in); c = '-'; }
    }

    tok[n++] = (char)c;
    while ((c = getc(in)) != EOF) {
        if (isdigit(c) || c=='.' || c=='e' || c=='E' || c=='+' || c=='-') {
            if (n + 1 >= sizeof tok) { fputs("ztwire: number token too long\n", stderr); return 1; }
            tok[n++] = (char)c;
        } else { ungetc(c, in); break; }
    }
    tok[n] = 0;
    char *end = NULL;
    double d = strtod(tok, &end);
    if (end != tok + n || n == 0) { fprintf(stderr, "ztwire: bad number '%s'\n", tok); return 1; }
    uint64_t b; memcpy(&b, &d, 8);
    /* Маркерим только классы, гибнущие хотя бы на одном носителе (матрица потерь):
       -0, ±Inf, NaN. +0/субнормали/normal едут написанием как есть. */
    zt_class k = zt_class_from_bits(b);
    if (k == ZT_NEG_ZERO || k == ZT_POS_INF || k == ZT_NEG_INF ||
        k == ZT_QUIET_NAN || k == ZT_SIGNAL_NAN)
        emit_marker(out, b);
    else fputs(tok, out);
    return 0;
}

/* ---------- строка: собрать целиком (без внешних кавычек), с лимитом ---------- */
static char *read_string(FILE *in, size_t *lenp) {
    size_t cap = 64, n = 0; char *s = malloc(cap);
    if (!s) { fputs("ztwire: out of memory\n", stderr); exit(1); }
    int escape = 0, c;
    while ((c = getc(in)) != EOF) {
        if (n + 2 >= cap) {
            if (cap >= MAX_STRING) { fputs("ztwire: string over 1 MiB limit\n", stderr); exit(1); }
            cap *= 2;
            char *s2 = realloc(s, cap);
            if (!s2) { free(s); fputs("ztwire: out of memory\n", stderr); exit(1); }
            s = s2;
        }
        if (escape) { escape = 0; s[n++] = (char)c; continue; }
        if (c == '\\') { escape = 1; s[n++] = (char)c; continue; }
        if (c == '"') { s[n] = 0; if (lenp) *lenp = n; return s; }
        s[n++] = (char)c;
    }
    free(s);
    fputs("ztwire: unterminated string\n", stderr); exit(1);
}

/* вывод строки: encode-режим экранирует "@zt:" -> "@@zt:" (все строки: ключи и значения) */
static void put_string_encoded(FILE *out, const char *s) {
    fputc('"', out);
    if (strncmp(s, PREFIX, PLEN) == 0) fputc('@', out);
    fputs(s, out);
    fputc('"', out);
}
/* вывод строки decode-режимом: "@@zt:" -> "@zt:" (unescape, все строки) */
static void put_string_decoded(FILE *out, const char *s) {
    fputc('"', out);
    if (strncmp(s, ESCAPED_PREFIX, PLEN + 1) == 0) fputs(s + 1, out);
    else fputs(s, out);
    fputc('"', out);
}

/* ---------- decode: маркер -> написание цели. 0=не маркер, 1=заменили, 2=отказ ---------- */
static int decode_marker(const char *s, FILE *out, int py_target, int downgrade) {
    if (strncmp(s, PREFIX, PLEN) != 0) return 0;
    const char *t = s + PLEN;
    if (!strcmp(t, "+0"))  { fputs(py_target ? "0"   : "\"" PREFIX "+0\"",  out); return 1; }
    if (!strcmp(t, "-0"))  { fputs(py_target ? "-0.0": "\"" PREFIX "-0\"",  out); return 1; }
    if (!strcmp(t, "+Inf")){ fputs(py_target ? "Infinity" : "\"" PREFIX "+Inf\"", out); return 1; }
    if (!strcmp(t, "-Inf")){ fputs(py_target ? "-Infinity": "\"" PREFIX "-Inf\"", out); return 1; }
    if (!strncmp(t, "qNaN:", 5) || !strncmp(t, "sNaN:", 5)) {
        int is_s = (t[0] == 's');
        const char *hex = t + 5;
        char *end = NULL;
        int ok = (strlen(hex) == 13);
        unsigned long long p = ok ? strtoull(hex, &end, 16) : 0;
        if (!ok || end != hex + 13) goto invalid_marker;
        if (p == 0) {
            /* sNaN:0 — биты +Inf, не NaN: грамматическая ошибка (SPEC §3);
               qNaN:0 — системный qNaN, потерь нет */
            if (is_s) goto invalid_marker;
            fputs(py_target ? "NaN" : "\"" PREFIX "qNaN:0000000000000\"", out); return 1;
        }
        if (!py_target) { put_string_decoded(out, s); return 1; } /* rfc: инертно */
        if (downgrade) { fputs("NaN", out); return 1; } /* явная потеря пейлоада */
        goto refuse;
    }
    if (!strncmp(t, "hex:", 4)) {
        const char *hex = t + 4;
        if (strlen(hex) != 16) goto invalid_marker;
        char *end = NULL; unsigned long long hb = strtoull(hex, &end, 16);
        if (end != hex + 16) goto invalid_marker;
        if (!py_target) { put_string_decoded(out, s); return 1; } /* rfc: инертно, любые биты */
        zt_class hk = zt_class_from_bits(hb);
        /* py-литералы не выражают Inf/NaN-биты (включая знак NaN): отказ;
           числовые биты: %.17g — гарантированный roundtrip (DBL_DECIMAL_DIG);
           C-locale обязателен: разделитель — точка (SPEC §8) */
        if (hk == ZT_POS_INF || hk == ZT_NEG_INF || zt_is_nan(hk)) goto refuse;
        double hd = 0; memcpy(&hd, &hb, 8);
        fprintf(out, "%.17g", hd); return 1;
    }
    if (!strcmp(t, "bottom")) {
        if (!py_target) { put_string_decoded(out, s); return 1; }
        goto refuse;
    }
    return 0; /* "@zt:"-строка вне грамматики маркеров — чужая строка, не трогаем */
invalid_marker:
    fprintf(stderr, "ztwire: invalid marker '%s' (grammar: sNaN payload!=0, no Inf/NaN bits in hex)\n", s);
    return 2;
refuse:
    fprintf(stderr, "ztwire: refuse: '%s' not expressible in py literals without bit loss (--downgrade for explicit loss)\n", s);
    return 2;
}

/* ---------- контекст ключ/значение, БЕЗ потери байтов (правка R3) ----------
 * Подглядываем следующий значимый символ; съеденные пробелы запоминаем в ws
 * (до 255; *stored — сколько реально сохранено) и дописываем их обратно в
 * вывод ПОСЛЕ строки: байтовый образ не меняется кроме маркеров. */
static int string_is_key(FILE *in, char *ws, size_t *stored) {
    size_t n = 0;
    int c;
    while ((c = getc(in)) != EOF && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
        if (n < 255) ws[n++] = (char)c;
    }
    if (c != EOF) ungetc(c, in);
    *stored = n;
    return c == ':';
}

/* ---------- инвентарь (диагностика) ---------- */
static long inv[ZT_CLASS_COUNT];
static void inventory_number(const char *tok) {
    double d = strtod(tok, NULL);
    uint64_t b; memcpy(&b, &d, 8);
    inv[zt_class_from_bits(b)]++;
}

/* ================== публичные потоковые функции ================== */

int ztwire_encode(FILE *in, FILE *out, const ztwire_opts *o) {
    int py = o && o->dialect_py;
    int c;
    while ((c = getc(in)) != EOF) {
        if (c == '"') { char *s = read_string(in, NULL); put_string_encoded(out, s); free(s); }
        else if (isdigit(c) || c == '-' || (py && (c == 'N' || c == 'I' || c == '+'))) {
            int r = lex_number(in, out, c, py);
            if (r) return 1;
        }
        else fputc(c, out);
    }
    return 0;
}

int ztwire_decode(FILE *in, FILE *out, const ztwire_opts *o, int dry) {
    int py_target = o && o->target_py;
    int downgrade = o && o->downgrade;
    char ws[256]; size_t stored = 0;
    int c, rc = 0;
    while ((c = getc(in)) != EOF) {
        if (c == '"') {
            char *s = read_string(in, NULL);
            int is_key = string_is_key(in, ws, &stored);
            if (is_key) {
                put_string_decoded(out, s);                 /* ключи: только unescape */
            } else {
                int r = decode_marker(s, out, py_target, downgrade);
                if (r == 2) rc = 2;
                else if (r == 0) put_string_decoded(out, s); /* чужая строка: unescape */
            }
            if (stored) fwrite(ws, 1, stored, out);
            free(s);
        }
        else fputc(c, out);
    }
    if (dry && rc == 2) fputs("ztwire: --check found refusals\n", stderr);
    return rc;
}

int ztwire_inventory(FILE *in, FILE *out, int json_out) {
    int c;
    long rc = 0;
    memset(inv, 0, sizeof inv);
    while ((c = getc(in)) != EOF) {
        if (c == '"') { char *s = read_string(in, NULL); free(s); }
        else if (isdigit(c) || c == '-' || (c == 'N') || (c == 'I')) {
            char tok[512]; size_t n = 0; tok[n++] = (char)c;
            while ((c = getc(in)) != EOF && n < sizeof(tok)-1 &&
                   (isalnum(c) || c=='.' || c=='e' || c=='E' || c=='+' || c=='-')) tok[n++] = (char)c;
            tok[n] = 0; if (c != EOF) ungetc(c, in);
            if (!strcmp(tok, "NaN")) inv[ZT_QUIET_NAN]++;
            else if (!strcmp(tok, "Infinity")) inv[ZT_POS_INF]++;
            else if (!strcmp(tok, "-Infinity")) inv[ZT_NEG_INF]++;
            else inventory_number(tok);
        }
    }
    long dangerous = inv[ZT_NEG_ZERO] + inv[ZT_POS_INF] + inv[ZT_NEG_INF] +
                     inv[ZT_QUIET_NAN] + inv[ZT_SIGNAL_NAN];
    if (json_out) {
        fprintf(out, "{\"v\":%d,\"+0\":%ld,\"-0\":%ld,\"+Inf\":%ld,\"-Inf\":%ld,\"qNaN\":%ld,"
               "\"sNaN\":%ld,\"subnormal\":%ld,\"normal\":%ld,\"dangerous\":%ld}\n",
               ZTWIRE_SPEC_VERSION,
               inv[ZT_POS_ZERO], inv[ZT_NEG_ZERO], inv[ZT_POS_INF], inv[ZT_NEG_INF],
               inv[ZT_QUIET_NAN], inv[ZT_SIGNAL_NAN], inv[ZT_SUBNORMAL], inv[ZT_NORMAL],
               dangerous);
    } else {
        const char *names[ZT_CLASS_COUNT] =
            {"normal","+0","-0","+Inf","-Inf","qNaN","sNaN","subnormal","bottom"};
        for (int i = 0; i < ZT_CLASS_COUNT; i++) if (inv[i]) fprintf(out, "%s %ld\n", names[i], inv[i]);
        if (dangerous) fprintf(out, "dangerous %ld\n", dangerous);
    }
    if (dangerous) rc = 3;
    return (int)rc;
}
