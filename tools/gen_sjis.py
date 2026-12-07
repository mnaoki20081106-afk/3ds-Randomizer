#!/usr/bin/env python3
# Shift-JIS（cp932）→ Unicode の表を C++ にする。Python の cp932 コーデック（公開の規格）から作る。ゲームのデータは使わない
leads = list(range(0x81, 0xA0)) + list(range(0xE0, 0xFD))
out = ['// tools/gen_sjis.py で作った表（cp932 → Unicode）。手で直さない',
       '#include "Sjis.hpp"', '', 'namespace rnd {', 'namespace {',
       '// [リードバイトの番号][トレイルバイト - 0x40]。0 = 割り当てなし',
       'const uint16_t kTable[%d][192] = {' % len(leads)]
for l in leads:
    row = []
    for t in range(0x40, 0x100):
        try: c = bytes([l, t]).decode('cp932'); v = ord(c) if len(c) == 1 and ord(c) < 0x10000 else 0
        except UnicodeDecodeError: v = 0
        row.append(v)
    out.append('    {' + ','.join(str(v) for v in row) + '},')
out += ['};', 'int LeadIndex(uint8_t b) {', '    if (b >= 0x81 && b <= 0x9F) return b - 0x81;',
        '    if (b >= 0xE0 && b <= 0xFC) return b - 0xE0 + 31;', '    return -1;', '}', '} // namespace', '',
        'uint16_t SjisChar(uint8_t lead, uint8_t trail) {', '    const int i = LeadIndex(lead);',
        '    if (i < 0 || trail < 0x40) return 0;', '    return kTable[i][trail - 0x40];', '}',
        'bool SjisLead(uint8_t b) { return LeadIndex(b) >= 0; }', '} // namespace rnd', '']
open('Sources/core/SjisTable.cpp', 'w').write('\n'.join(out))
