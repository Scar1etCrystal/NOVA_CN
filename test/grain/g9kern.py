# Emulate the G9 grain-size kernel builder (0x0641241a..0x06412600, G9 v2.7) for the tap sets of size classes 0..5.
import sys, struct; import os; sys.path.insert(0, os.path.join(os.environ.get('GX80_ROOT', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')), 'tmp', 'g9', 'scripts'))
from emu import *
from capstone import *
u = mk(); md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
end = 0x64125f6
for i in []:
    if i.mnemonic.startswith('pop') or i.mnemonic == 'bx': end = i.address; break
lit = struct.unpack('<I', u.mem_read((0x6412598 + 4 & ~3) + 0x78, 4))[0]
def kern(a, b, c):
    T = 0x10010000; u.mem_write(T, struct.pack('<HHHHHH', a & 0xffff, 0, b & 0xffff, 0, c & 0xffff, 0))
    u.reg_write(UC_ARM_REG_R5, T); u.reg_write(UC_ARM_REG_SP, 0x100f0000); u.reg_write(UC_ARM_REG_R4, 0x10020000)
    u.emu_start(0x641241a | 1, 0x6412590, count=100000)
    u.reg_write(UC_ARM_REG_R0, 0); u.emu_start(0x6412598 | 1, end, count=100000)
    return struct.unpack('<25h', u.mem_read(lit, 50))
if __name__ == '__main__':
    print('store end', hex(end), 'array', hex(lit))
    for t in ((52, 7, -1), (44, 9, 1), (40, 11, 1)):
        k = kern(*t); print(t, 'sum', sum(k)); [print('   ', k[r*5:r*5+5]) for r in range(5)]
