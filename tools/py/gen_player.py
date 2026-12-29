"""Sklada odtwarzacz 6502 (src/export/player) i zapisuje go jako src/export/PlayerCode.h.

Uzycie: python gen_player.py [katalog bin z ca65 i ld65]
"""
import os, subprocess, sys, tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../..'))
SRC = os.path.join(ROOT, 'src/export/player')
BIN = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, '../NitroNES/cc65-snapshot-win32/bin')

def build(name, defines):
    with tempfile.TemporaryDirectory() as d:
        obj, out, labels = (os.path.join(d, name + e) for e in ('.o', '.bin', '.lbl'))
        subprocess.run([os.path.join(BIN, 'ca65'), '-g', '-I', SRC, *defines, '-o', obj, os.path.join(SRC, 'player.s')], check=True)
        subprocess.run([os.path.join(BIN, 'ld65'), '-C', os.path.join(SRC, 'player.cfg'), '-Ln', labels, '-o', out, obj], check=True)
        code = open(out, 'rb').read()
    assert len(code) == 4096
    print(name, 4090 - len(code[:4090].rstrip(b'\xff')), 'bajtow wolnych')
    return code

def table(name, code):
    rows = [', '.join('0x%02X' % b for b in code[i:i + 24]) for i in range(0, len(code), 24)]
    return 'inline constexpr std::array<uint8_t, 4096> %s = {\n    %s};\n' % (name, ',\n    '.join(rows))

if __name__ == '__main__':
    nes, nsf = build('nes', []), build('nsf', ['-D', 'NSF=1'])
    text = ('#pragma once\n#include <array>\n#include <cstdint>\n\n'
            '// Kod maszynowy $F000-$FFFF. Wygenerowane przez tools/py/gen_player.py z src/export/player; nie edytowac recznie.\n'
            + table('PLAYER_NES', nes) + '\n' + table('PLAYER_NSF', nsf))
    open(os.path.join(ROOT, 'src/export/PlayerCode.h'), 'w', newline='\r\n').write(text)
