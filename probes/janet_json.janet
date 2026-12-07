# Probe: janet-json — witness of Janet (stdlib json) on the test vectors.
# Contract: PROTOCOL.md. A witness never judges.
# Run: janet probes/janet_json.janet [vectors.json]
# Ограничение свидетеля: janet не даёт битов float напрямую (нет reinterpret);
# честная замена: арифметические пробы (nan?/inf?/знак/равенство) + текст JSON.

(def VEC (if (> (length (dyn :args)) 1) ((dyn :args) 1) "vectors.json"))
(def data (json-decode (slurp VEC)))

(defn nan? [x] (not= x x))
(defn pos-inf? [x] (= x math/inf))
(defn neg-inf? [x] (= x (- math/inf)))
(defn sign-neg? [x]
  # знак нуля: 1/x = -inf у -0
  (and (= x 0) (= (- math/inf) (/ 1 x))))

(defn classify [x]
  (cond
    (nan? x) "NaN(class-unverifiable)"
    (pos-inf? x) "+Inf"
    (neg-inf? x) "-Inf"
    (= x 0) (if (sign-neg? x) "-0" "+0")
    (< (math/abs x) 2.2250738585072014e-308) "subnormal(approx)"
    "normal"))

(print (string `{"probe":"janet-json","env":"janet ` janet/version `, stdlib json"}`))

(each v (data :vectors)
  (def lit (v :literal))
  (def vid (v :id))
  (def [x ok] (protect (parse lit)))
  (if (or (not ok) (not (number? x)))
    (print (string `{"probe":"janet-json","vector":"` vid `","case":"S1-parse","input":"` lit
                    `","output":"parse-failed-or-not-number","status":"error"}`))
    (do
      (print (string `{"probe":"janet-json","vector":"` vid `","case":"S1-parse","input":"` lit
                      `","output":"(bits-unavailable)","class_out":"` (classify x) `","status":"ok"}`))
      (def [s ok2] (protect (string (json/encode x))))
      (if (not ok2)
        (print (string `{"probe":"janet-json","vector":"` vid `","case":"S2-serialize","input":"-",
                        "output":"encode-error","status":"error"}`))
        (do
          (print (string `{"probe":"janet-json","vector":"` vid `","case":"S2-serialize","input":"-",
                          "output":"` s `","status":"ok"}`))
          (def [y ok3] (protect (json-decode s)))
          (cond
            (not ok3)
              (print (string `{"probe":"janet-json","vector":"` vid `","case":"S3-roundtrip","input":"` s
                              `","output":"decode-error","status":"error"}`))
            (and (number? y) (nan? x) (nan? y))
              (print (string `{"probe":"janet-json","vector":"` vid `","case":"S3-roundtrip","input":"` s
                              `","output":"nan-both","status":"ok","bits_equal":"unverifiable"}`))
            (and (number? y) (nan? x))
              (print (string `{"probe":"janet-json","vector":"` vid `","case":"S3-roundtrip","input":"` s
                              `","output":"nan-lost","status":"ok","bits_equal":"false"}`))
            (and (number? y) (= x y) (not (nan? x)))
              (print (string `{"probe":"janet-json","vector":"` vid `","case":"S3-roundtrip","input":"` s
                              `","output":"arith-equal","status":"ok","bits_equal":"arith-eq (subnormal caveat)"}`))
            (number? y)
              (print (string `{"probe":"janet-json","vector":"` vid `","case":"S3-roundtrip","input":"` s
                              `","output":"arith-not-equal","status":"ok","bits_equal":"false"}`))
            (print (string `{"probe":"janet-json","vector":"` vid `","case":"S3-roundtrip","input":"` s
                            `","output":"type-substituted","status":"error"}`))))
      (when (index-of (v :class) ["+0" "-0"])
        (print (string `{"probe":"janet-json","vector":"` vid `","case":"S4-compare","input":"` lit
                        `","output":"` (= x 0) `","signbit":"` (sign-neg? x) `","status":"ok"}`))))))
