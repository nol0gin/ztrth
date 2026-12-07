# Probe: julia-json — witness of Julia (stdlib JSON) on the test vectors.
# Contract: PROTOCOL.md. A witness never judges.
# Run: julia probes/julia_json.jl [vectors.json]   (Julia 1.x, stdlib JSON)

using JSON

const VEC = length(ARGS) >= 1 ? ARGS[1] : "vectors.json"
data = JSON.parsefile(VEC)

bits(x::Float64) = string(reinterpret(UInt64, x); base=16, pad=16)

function klass(x::Float64)
    b = reinterpret(UInt64, x)
    sign, exp, mant = b >> 63, (b >> 52) & 0x7FF, b & 0x000FFFFFFFFFFFFF
    if exp == 0x7FF
        mant == 0 && return sign == 1 ? "-Inf" : "+Inf"
        return (mant >> 51) & 1 == 1 ? "qNaN" : "sNaN"
    end
    if exp == 0
        mant == 0 && return sign == 1 ? "-0" : "+0"
        return "subnormal"
    end
    return "normal"
end

jout(d::Dict) = sprint(io -> JSON.print(io, d))
jout(a::Vector) = sprint(io -> JSON.print(io, a))

println(jout(Dict("probe" => "julia-json",
                  "env" => string("julia ", VERSION, ", stdlib JSON"))))

for v in data["vectors"]
    lit, vid = v["literal"], v["id"]
    # S1 parse
    x = try
        parse(Float64, lit)
    catch e
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S1-parse",
                          "input" => lit, "output" => sprint(showerror, e), "status" => "error")))
        continue
    end
    println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S1-parse",
                      "input" => lit, "output" => bits(x), "class_out" => klass(x), "status" => "ok")))
    # S2 serialize
    s = try
        sprint(io -> JSON.print(io, x))
    catch e
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S2-serialize",
                          "input" => bits(x), "output" => sprint(showerror, e), "status" => "error")))
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3-roundtrip",
                          "input" => bits(x), "output" => "refused-at-serialize", "status" => "error")))
        # S2b: opt-in allownan=true — реальный путь практика, одна опция
        s2 = try
            sprint(io -> JSON.print(io, x; allownan=true))
        catch e2
            println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S2b-allownan",
                              "input" => bits(x), "output" => sprint(showerror, e2), "status" => "error")))
            continue
        end
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S2b-allownan",
                          "input" => bits(x), "output" => s2, "status" => "ok")))
        y2 = try
            JSON.parse(s2; allownan=true)
        catch e2
            println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3b-allownan-roundtrip",
                              "input" => s2, "output" => sprint(showerror, e2), "status" => "error")))
            continue
        end
        if y2 isa Float64
            println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3b-allownan-roundtrip",
                              "input" => bits(x), "output" => bits(y2), "status" => "ok",
                              "bits_equal" => bits(x) == bits(y2))))
        else
            println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3b-allownan-roundtrip",
                              "input" => s2, "output" => string(typeof(y2), " ", repr(y2)), "status" => "error")))
        end
        continue
    end
    println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S2-serialize",
                      "input" => bits(x), "output" => s, "status" => "ok")))
    # S3 roundtrip
    y = try
        JSON.parse(s)
    catch e
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3-roundtrip",
                          "input" => s, "output" => sprint(showerror, e), "status" => "error")))
        continue
    end
    if y isa Float64
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3-roundtrip",
                          "input" => bits(x), "output" => bits(y), "status" => "ok",
                          "bits_equal" => bits(x) == bits(y))))
    else
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S3-roundtrip",
                          "input" => s, "output" => string(typeof(y), " ", repr(y)), "status" => "error")))
    end
    # S4 compare (zeros only)
    if v["class"] in ("+0", "-0")
        println(jout(Dict("probe" => "julia-json", "vector" => vid, "case" => "S4-compare",
                          "input" => lit, "output" => string(x == 0),
                          "signbit" => string(signbit(x)), "status" => "ok")))
    end
end
