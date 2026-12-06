# 元の exe を逆コンパイルした C#（YKWrandomizer.Yokai_Watch.Common/*.cs）から、
# 妖怪ウォッチ2 の表（YW2）を取り出して Sources/core/Yw2Tables.cpp を作る。
# 並び順は C# の Dictionary の挿入順のまま（ランダム選択の母集団になる）。
import re, sys, pathlib
src = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])

def block(name):
    text = (src / f"{name}.cs").read_text(encoding="utf-8")
    m = re.search(r"public static (?:Dictionary<\w+, string>|List<uint>) YW2 = new [^{;]*(\{.*?\n\t\};|\(\);)", text, re.S)
    if not m: raise SystemExit(f"{name}: YW2 not found")
    return m.group(1)

def dict_entries(name):
    b = block(name)
    return [(int(k), v.encode().decode("unicode_escape") if "\\u" in v else v)
            for k, v in re.findall(r'\{\s*(-?\d+)u?,\s*"((?:[^"\\]|\\.)*)"\s*\}', b)]

def list_entries(name):
    return [int(x) for x in re.findall(r"(\d+)u", block(name))]

def esc(s): return s.replace("\\", "\\\\").replace('"', '\\"')

tables = ["Items", "Attacks", "Techniques", "Inspirits", "Soultimates", "Skills", "YokaiScoutable", "YokaiStatic", "YokaiBoss"]
lines = ["// tools/gen/gen_tables.py で生成（手で直さない）", '#include "Yw2Tables.hpp"', "", "namespace rnd {", "namespace yw2 {"]
for t in tables:
    e = dict_entries(t)
    lines.append(f"const IdName k{t}[] = {{")
    lines += [f'    {{0x{k & 0xffffffff:08X}u, "{esc(v)}"}},' for k, v in e]
    lines.append("};")
    lines.append(f"const size_t k{t}Count = {len(e)};")
tr = dict_entries("Tribes")
lines.append("const char *const kTribes[] = {" + ", ".join(f'"{esc(v)}"' for _, v in sorted(tr)) + "};")
lines.append(f"const size_t kTribesCount = {len(tr)};")
ua = list_entries("YokaiUnscoutableAutorized")
lines.append("const uint32_t kUnscoutableAllowed[] = {" + ", ".join(f"0x{x:08X}u" for x in ua) + "};")
lines.append(f"const size_t kUnscoutableAllowedCount = {len(ua)};")
lines += ["} // namespace yw2", "} // namespace rnd", ""]
out.write_text("\n".join(lines), encoding="utf-8")
print({t: len(dict_entries(t)) for t in tables}, "tribes", len(tr), "unscoutable", len(ua))
