| вектор | класс | python | js | rust | cbor | msgpack | postgres | julia | nim |
|---|---|---|---|---|---|---|---|---|---|
| p0 | +0 | keeps | keeps | keeps | keeps | keeps | keeps | keeps | keeps |
| n0 | -0 | keeps | silent-loss | keeps | keeps | keeps | json keeps / jsonb silent-loss | keeps | keeps |
| pinf | +Inf | keeps | distorts | crashes | keeps | keeps | distorts (→ string "Infinity") | refuses* | refuses** |
| ninf | -Inf | keeps | distorts | crashes | keeps | keeps | distorts (→ string "-Infinity") | refuses* | refuses** |
| qnan0 | qNaN | keeps | distorts | crashes | keeps | keeps | distorts (→ string "NaN") | refuses* | distorts*** (→ строка "nan") |
| qnan42 | qNaN | keeps (S1: quieted) | distorts (S1: quieted) | crashes (S1: quieted) | keeps | keeps | distorts (no payload lane) | refuses* (S1: quieted) | distorts*** (S1: quieted) |
| snan1 | qNaN | keeps (S1: quieted) | distorts (S1: quieted) | crashes (S1: quieted) | keeps | keeps | distorts (no s/q lane) | refuses* (S1: quieted) | distorts*** (S1: quieted) |
| submin | subnormal | keeps | keeps | keeps | keeps | keeps | keeps (bit-exact via numeric) | keeps | keeps |
| submax | subnormal | keeps | keeps | keeps | keeps | keeps | keeps (bit-exact via numeric) | keeps | keeps |
| subneg | subnormal | keeps | keeps | keeps | keeps | keeps | keeps (bit-exact via numeric) | keeps | keeps |
| norm1 | normal | keeps | keeps | keeps | keeps | keeps | keeps (1e400 stays exact decimal) | keeps | keeps |
| normmin | normal | keeps | keeps | keeps | keeps | keeps | keeps | keeps | keeps |

PostgreSQL 18.7 — единственный носитель с двумя внутренними дорожками: текстовый `json`
хранит написание как есть (знак `-0` жив), `jsonb` переводит число в `numeric` (знак `-0`
умирает, но субнормали и `-4.94e-324` возвращаются бит-в-бит, а `1e400` не переполняется —
точный decimal). Inf/NaN в json-выходе подменяются строками `"Infinity"`/`"NaN"`
(класс-подмена; симметричный каст строки в float8 восстанавливает биты). Вход не-RFC
литерала `NaN` честно отвергается: `Token "NaN" is invalid`. NaN-пейлоад непредставим
литералом: единственный вход `'NaN'` даёт системный 7ff8000000000000. В float8-сравнении
PG отвечает `NaN = NaN → true` (политика PG, не IEEE). Проба: probes/postgres_specials.sql,
запуск без драйверов и pip (биты читает encode(float8send(v),'hex')).

Julia 1.11 + JSON.jl (7.12, третья волна) — самый честный текстовый носитель после python:
`-0.0` и субнормали ездят бит-в-бит, написание сохраняется. \* Inf/NaN ОТКАЗ на сериализации
по умолчанию (`ArgumentError: Inf not allowed to be written in JSON spec; pass allownan=true`),
то есть честный отказ, а не потеря. Практическая деталь: документированный выход
`allownan=true` на скалярном `JSON.print(io, x)` в JSON.jl даёт `MethodError` (проба S2b) —
опция на этом пути сломана; работает она у табличных выводов. qNaN-пейлоад умирает уже
на `parse` (S1: quieted в системный qNaN). Проба: probes/julia_json.jl
(JSON.jl доустановлен в окружение морфа 7.12).

Nim 2.2 + stdlib json (7.12, третья волна). \*\* Inf/NaN гибнут ДО сериализации: `parseFloat`
не знает литералов `Infinity`/`-Infinity` (честный отказ на входе). \*\*\* NaN проходит
`parseFloat` (пейлоад умер там же, S1: quieted), но `$(%x)` выдаёт СТРОКУ `"nan"` —
класс-подмена числа строкой; обратный парс возвращает JString. `-0` и субнормали:
честные, бит-в-бит. Проба: probes/nim_json.nim.

Janet 1.x (7.12): в поставке НЕТ стандартного JSON (модуль json отсутствует, jpm не
установлен) — носитель без JSON-полосы; проба не снята (results_janet.jsonl —
not-supported). Практика janet — ztwire CLI снаружи или third-party модуль; вопрос
отложен в бэклог (порты #15).

Судья: ./ztrth judge (ядро на Си); агрегатор probes/judge_summary.py; приговор «crashes»
в матрице означает «носитель честно отказал» (упал или отверг), а не молчал.
