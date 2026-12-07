# ztrth

[English](README.md) | [Русский](README.ru.md) | [中文](README.zh.md)

**Specials conformance harness and wire protocol**: bit-exact transport for
IEEE-754 binary64 special values across language boundaries.

JSON says `-0` is `0`, JavaScript turns `NaN` into `null` and then `+0`, rust's
serde_json refuses to carry infinities, PostgreSQL jsonb silently drops the sign
of `-0`. Every runtime bends the specials its own way, and the losses cross
language borders silently. ztrth is a measurement instrument and a transport
for exactly those values.

```
L0  zt-core    bit optics: 9 canonical classes, NaN payloads, the judge
               (freestanding C, one header, no allocation — Rust-portable 1:1)
L1  zt-frame   ZT-WIRE binary value frame: integer transport, self-delimiting,
               one canonical byte image per value (non-malleable), zero-alloc
               resumable cursor for async feeds
L2  ztwire     text projections of the frame (@zt: markers for JSON landscapes)
L3  CLI        encode / decode / inventory / check
```

The frame, not JSON, is the heart. JSON is one projection of it.

## Which lane do I need? (read this first)

| your boundary | honest already? | use |
|---|---|---|
| text / JSON-ish (python, js, pg, julia, nim, php, …) | no — signs die, classes substitute | **ztwire**: `@zt:` markers through the text stream |
| binary (CBOR, MessagePack, your own pipes) | mostly yes | **ZT-WIRE frame**: `libzt.a`, `include/ztframe.h` — move bits, tag specials |
| measuring a runtime you just met | — | **probes + judge**: run `probes/<lang>` on `vectors.json`, verdicts from the C core |

Two lanes, one classification core. A carrier never needs new markers — only a new probe.

## Recipes: where ztwire plugs into your stack

- **python**: `text = json.dumps(obj)` → `ztwire encode --dialect=py` → boundary →
  `ztwire decode --target=py` → `json.loads`. The py dialect already accepts
  `NaN/Infinity/-Infinity` (and `Inf/-Inf` for the julia/R habit).
- **js/node**: the loss happens *inside* `JSON.stringify` (`-0 → "0"`, `NaN → null`) —
  encode must run before it, via a replacer:
  `JSON.stringify(obj, (k,v) => typeof v === "number" && !Number.isFinite(v) || Object.is(v,-0)
  ? markerFor(v) : v)` — or move the crossing to text you already have. (Full recipe:
  docs/AUDIT_7_12.md §3, backlog #20.)
- **PostgreSQL**: keep `json`, not `jsonb`, on specials columns (jsonb drops `-0` into
  numeric); for Inf/NaN use the float8 hex lane from probes/postgres_specials.sql.
- **julia** (probed 7.12): `-0`/subnormals ride bit-exact; Inf/NaN refuse at
  serialization by default — pre-encode with `--dialect=py`.
- **nim** (probed 7.12): `parseFloat` rejects `Infinity`; `NaN` serializes to the
  *string* `"nan"` (class substitution) — pre-encode, always.
- **wasm**: f64 lanes are honest; sNaN quiets when packed in JS — use the frame's
  BITS lane (0x08) for signed NaN.

## Quick start

```sh
make                # builds ztrth (core console) and ztwire (codec, static)
make test           # lattice + frame + roundtrip through real node + adversarial + fuzz
```

Port a payload through a hostile boundary (node JSON here; any carrier works):

```sh
printf '{"v": -0.0, "w": NaN}\n' | ./ztwire encode --dialect=py > payload.zt.json
node -e 'let d="";process.stdin.on("data",c=>d+=c).on("end",()=>{for(const L of d.trim().split("\n"))process.stdout.write(JSON.stringify(JSON.parse(L))+"\n")})' < payload.zt.json \
  | ./ztwire decode --target=py
# {"v": -0.0, "w": NaN}   — the sign of -0 and the NaN came back alive
```

Without ztwire the same crossing eats both values: `-0` becomes `0`, `NaN`
becomes `null` (see the loss matrix below).

Gate a pipeline (CI contract):

```sh
./ztwire inventory --json --dialect=py < data.json    # exit 3 = dangerous specials found
./ztwire decode --check --target=py < payload.zt.json # exit 2 = refusals, dry run
```

Core console:

```sh
./ztrth class -0                                     # -> -0
./ztrth bits 8000000000000000
./ztrth judge 8000000000000000 0000000000000000      # -> -0 -> +0 : silent-loss
./ztrth frame 8000000000000000                       # canonical ZT-WIRE frame (hex)
```

## The loss matrix (measured, not documented)

| vector | class | python | JS | rust | cbor | msgpack | postgres json/jsonb | wasm carry |
|---|---|---|---|---|---|---|---|---|
| n0 | -0 | keeps | **silent-loss** | keeps | keeps | keeps | json keeps / **jsonb silent-loss** | keeps |
| ±Inf | ±Inf | keeps* | **distorts→null** | **crashes** | keeps | keeps | **distorts→string** | keeps |
| NaN | qNaN | keeps* | **distorts→null→+0** | **crashes** | keeps | keeps | **distorts→string** | keeps |
| payload NaN | qNaN | **quieted** | — | — | keeps | keeps | no payload lane | **keeps** |
| sNaN | sNaN | quieted | — | quieted at parse | keeps | keeps | — | **quieted at JS packing** |
| subnormals | sub | keeps | keeps | keeps | keeps | keeps | keeps (bit-exact) | keeps |

\* python survives but prints non-RFC spellings (`Infinity`, `NaN`).

Probes are witnesses in the carrier's own language (`probes/`), one JSONL
evidence line per case, judged by `zt_judge` — never self-graded. PostgreSQL
18 is the first dual-lane carrier measured (text `json` vs binary `jsonb`);
WASM f64/i64 reinterpret lanes are the reference binary boundary.

## Wire protocol

Markers (text projection): `"@zt:-0"`, `"@zt:+Inf"`, `"@zt:qNaN:<13hex>"`,
`"@zt:hex:<16hex>"` … — inert strings any JSON carrier survives. Only classes
that die on real carriers get markers; `+0`/subnormal/normal spellings ride
untouched, byte-for-byte. Decode refuses what the target cannot express
without bit loss (exit 2); `--downgrade` opts into documented loss. Object
keys are never rewritten; user `"@zt:"` strings roundtrip via the `"@@zt:"`
escape. Full grammar and refusal semantics: **docs/SPEC_v1.md**.

## Conformance bar for language ports

`encode -> real carrier runtime -> decode` returns original bits for every
vector in `vectors.json`; spellings byte-identical; refusals exit non-zero;
keys survive; random bytes never crash (fuzz bar). Reference C implementation:
`tools/ztwire.c`; the crossings in iron: `tools/asm/zt_bits_x86_64.asm`.

## Status

Draft v1.1 — core and frame frozen in shape, spec text stabilizing.
Roadmap: Go, PHP, Lua ports; Rust static binary delivery; NASM twin probe.

## Authors / license

human:nol0gin + agent:nevis (so far GLM-5.3) — see AUTHORS.md. MIT.
