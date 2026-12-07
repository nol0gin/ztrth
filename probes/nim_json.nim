# Probe: nim-json — witness of Nim (stdlib json) on the test vectors.
# Contract: PROTOCOL.md. A witness never judges.
# Run: nim r --hints:off probes/nim_json.nim [vectors.json]

import std/[json, strutils, os]

let VEC = if paramCount() >= 1: paramStr(1) else: "vectors.json"
let data = parseFile(VEC)

func bitsOf(x: float64): string =
  let b = cast[uint64](x)
  toLowerAscii(b.toHex(16))

func klass(x: float64): string =
  let b = cast[uint64](x)
  let sign = b shr 63
  let expo = (b shr 52) and 0x7FF'u64
  let mant = b and 0x000FFFFFFFFFFFFF'u64
  if expo == 0x7FF'u64:
    if mant == 0: return if sign == 1'u64: "-Inf" else: "+Inf"
    return if ((mant shr 51) and 1'u64) == 1'u64: "qNaN" else: "sNaN"
  if expo == 0'u64:
    if mant == 0: return if sign == 1'u64: "-0" else: "+0"
    return "subnormal"
  "normal"

proc emit(j: JsonNode) = echo $j

emit %*{"probe": "nim-json", "env": "nim " & NimVersion & ", stdlib json"}

for v in data["vectors"].items:
  let lit = v["literal"].getStr
  let vid = v["id"].getStr
  var x: float64 = 0.0
  var parsed = true
  try:
    x = parseFloat(lit)
  except CatchableError:
    parsed = false
    emit %*{"probe": "nim-json", "vector": vid, "case": "S1-parse", "input": lit,
            "output": getCurrentExceptionMsg(), "status": "error"}
    emit %*{"probe": "nim-json", "vector": vid, "case": "S3-roundtrip", "input": lit,
            "output": "refused-at-parse", "status": "error"}
  if not parsed: continue
  emit %*{"probe": "nim-json", "vector": vid, "case": "S1-parse", "input": lit,
          "output": bitsOf(x), "class_out": klass(x), "status": "ok"}

  var s = ""
  var serialized = true
  try:
    s = $(%x)
  except CatchableError:
    serialized = false
    emit %*{"probe": "nim-json", "vector": vid, "case": "S2-serialize", "input": bitsOf(x),
            "output": getCurrentExceptionMsg(), "status": "error"}
  if not serialized: continue
  emit %*{"probe": "nim-json", "vector": vid, "case": "S2-serialize", "input": bitsOf(x),
          "output": s, "status": "ok"}

  var node: JsonNode = nil
  try:
    node = parseJson(s)
  except CatchableError:
    emit %*{"probe": "nim-json", "vector": vid, "case": "S3-roundtrip", "input": s,
            "output": getCurrentExceptionMsg(), "status": "error"}
    continue
  if node.kind == JFloat:
    let y = node.getFloat
    emit %*{"probe": "nim-json", "vector": vid, "case": "S3-roundtrip", "input": bitsOf(x),
            "output": bitsOf(y), "status": "ok", "bits_equal": bitsOf(x) == bitsOf(y)}
  elif node.kind == JInt:
    # nim stdlib json парсит целое как JInt: напишем честно, судья решит
    let y = float64(node.getInt)
    emit %*{"probe": "nim-json", "vector": vid, "case": "S3-roundtrip", "input": bitsOf(x),
            "output": bitsOf(y), "output_kind": "JInt", "status": "ok",
            "bits_equal": bitsOf(x) == bitsOf(y)}
  else:
    emit %*{"probe": "nim-json", "vector": vid, "case": "S3-roundtrip", "input": s,
            "output": "kind=" & $node.kind, "status": "error"}

  if v["class"].getStr in ["+0", "-0"]:
    emit %*{"probe": "nim-json", "vector": vid, "case": "S4-compare", "input": lit,
            "output": $(x == 0.0), "signbit": $(cast[uint64](x) shr 63 == 1'u64), "status": "ok"}
