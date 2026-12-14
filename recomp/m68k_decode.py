"""68000 instruction decoder for the Keio static recompiler.

decode(mem, addr) -> Insn.  `mem` is a callable mem(addr, nbytes) -> bytes (big-endian source image).
Only the plain 68000 ISA is handled (the Mega Drive / Mega-CD CPUs are both 68000s).
"""
import struct

SZ = {0: 1, 1: 2, 2: 4}          # standard 2-bit size field
MOVE_SZ = {1: 1, 3: 2, 2: 4}     # MOVE's size field
CC = ['t', 'f', 'hi', 'ls', 'cc', 'cs', 'ne', 'eq', 'vc', 'vs', 'pl', 'mi', 'ge', 'lt', 'gt', 'le']


class DecodeError(Exception):
    pass


class EA:
    """Effective address operand.  kind: dreg areg ind postinc predec disp index absw absl pcdisp pcindex imm"""
    def __init__(self, kind, reg=0, disp=0, xreg=None, xlong=False, value=None):
        self.kind, self.reg, self.disp, self.xreg, self.xlong, self.value = kind, reg, disp, xreg, xlong, value

    def __repr__(self):
        k = self.kind
        if k == 'dreg': return f'd{self.reg}'
        if k == 'areg': return f'a{self.reg}'
        if k == 'ind': return f'(a{self.reg})'
        if k == 'postinc': return f'(a{self.reg})+'
        if k == 'predec': return f'-(a{self.reg})'
        if k == 'disp': return f'{self.disp}(a{self.reg})'
        if k == 'index': return f'{self.disp}(a{self.reg},{self.xreg}.{"l" if self.xlong else "w"})'
        if k == 'absw': return f'${self.value & 0xffffffff:x}.w'
        if k == 'absl': return f'${self.value:x}.l'
        if k == 'pcdisp': return f'${self.value:x}(pc)'
        if k == 'pcindex': return f'${self.value:x}(pc,{self.xreg}.{"l" if self.xlong else "w"})'
        if k == 'imm': return f'#${self.value:x}'
        return k

    @property
    def is_mem(self):
        return self.kind not in ('dreg', 'areg', 'imm')


class Insn:
    def __init__(self, addr, op, **kw):
        self.addr, self.op = addr, op
        self.size = kw.pop('size', 0)
        self.src = kw.pop('src', None)
        self.dst = kw.pop('dst', None)
        self.cond = kw.pop('cond', None)
        self.target = kw.pop('target', None)      # static branch/call target
        self.extra = kw
        self.length = 0
        self.opcode = 0

    # control-flow classification
    @property
    def is_branch(self): return self.op in ('bra', 'bcc', 'dbcc')
    @property
    def is_call(self): return self.op in ('bsr', 'jsr')
    @property
    def ends_block(self):
        return self.op in ('bra', 'jmp', 'rts', 'rte', 'rtr', 'stop', 'illegal', 'trap', 'reset') or \
               (self.op == 'jsr' and self.target is None) or self.op == 'bsr' or self.op == 'jsr'
    @property
    def falls_through(self):
        return self.op not in ('bra', 'jmp', 'rts', 'rte', 'rtr', 'illegal', 'stop')

    def __repr__(self):
        s = self.op + (('.' + {1: 'b', 2: 'w', 4: 'l'}[self.size]) if self.size else '')
        if self.cond: s += ':' + self.cond
        ops = [repr(o) for o in (self.src, self.dst) if o is not None]
        if self.target is not None: ops.append(f'${self.target:x}')
        if self.extra: ops.append(str(self.extra))
        return f'{self.addr:06x}: {s} ' + ', '.join(ops)


def s8(v): return v - 0x100 if v & 0x80 else v
def s16(v): return v - 0x10000 if v & 0x8000 else v
def s32(v): return v - 0x100000000 if v & 0x80000000 else v


class _Reader:
    def __init__(self, mem, addr):
        self.mem, self.start, self.pc = mem, addr, addr

    def u16(self):
        v = struct.unpack('>H', self.mem(self.pc, 2))[0]
        self.pc += 2
        return v

    def u32(self):
        v = struct.unpack('>I', self.mem(self.pc, 4))[0]
        self.pc += 4
        return v


def _ea(r, mode, reg, size):
    if mode == 0: return EA('dreg', reg)
    if mode == 1: return EA('areg', reg)
    if mode == 2: return EA('ind', reg)
    if mode == 3: return EA('postinc', reg)
    if mode == 4: return EA('predec', reg)
    if mode == 5: return EA('disp', reg, disp=s16(r.u16()))
    if mode == 6:
        ext = r.u16()
        if ext & 0x0100:
            raise DecodeError('full extension word (020+)')
        x = ('a' if ext & 0x8000 else 'd') + str((ext >> 12) & 7)
        return EA('index', reg, disp=s8(ext & 0xff), xreg=x, xlong=bool(ext & 0x0800))
    if mode == 7:
        if reg == 0: return EA('absw', value=s16(r.u16()) & 0xffffffff)
        if reg == 1: return EA('absl', value=r.u32())
        if reg == 2:
            base = r.pc
            return EA('pcdisp', value=(base + s16(r.u16())) & 0xffffffff)
        if reg == 3:
            base = r.pc
            ext = r.u16()
            if ext & 0x0100:
                raise DecodeError('full extension word (020+)')
            x = ('a' if ext & 0x8000 else 'd') + str((ext >> 12) & 7)
            return EA('pcindex', value=(base + s8(ext & 0xff)) & 0xffffffff, xreg=x, xlong=bool(ext & 0x0800))
        if reg == 4:
            if size == 4: v = r.u32()
            elif size == 2: v = r.u16()
            else: v = r.u16() & 0xff
            return EA('imm', value=v)
    raise DecodeError(f'bad ea mode {mode}/{reg}')


def _imm(r, size):
    if size == 4: return r.u32()
    v = r.u16()
    return v & 0xff if size == 1 else v


def decode(mem, addr):
    r = _Reader(mem, addr)
    w = r.u16()
    i = _decode(r, w, addr)
    i.length = r.pc - addr
    i.opcode = w
    return i


def _decode(r, w, addr):
    hi = w >> 12
    mode, reg = (w >> 3) & 7, w & 7
    rx = (w >> 9) & 7
    ss = (w >> 6) & 3

    if hi == 0:
        if w & 0x0100 and mode == 1:                       # movep
            size = 4 if w & 0x40 else 2
            disp = s16(r.u16())
            if w & 0x80:
                return Insn(addr, 'movep_to_mem', size=size, src=EA('dreg', rx), dst=EA('disp', reg, disp=disp))
            return Insn(addr, 'movep_from_mem', size=size, src=EA('disp', reg, disp=disp), dst=EA('dreg', rx))
        if w & 0x0100 or (w & 0x0f00) == 0x0800:           # bit ops
            op = ['btst', 'bchg', 'bclr', 'bset'][ss]
            if w & 0x0100:
                bit = EA('dreg', rx)
            else:
                bit = EA('imm', value=r.u16() & 0xff)
            dst = _ea(r, mode, reg, 1)
            size = 4 if dst.kind == 'dreg' else 1
            return Insn(addr, op, size=size, src=bit, dst=dst)
        kind = (w >> 9) & 7
        ops = {0: 'or', 1: 'and', 2: 'sub', 3: 'add', 5: 'eor', 6: 'cmp'}
        if kind in ops and ss != 3:
            size = SZ[ss]
            imm = _imm(r, size)
            if mode == 7 and reg == 4:
                if kind in (0, 1, 5):
                    return Insn(addr, ops[kind] + '_to_' + ('ccr' if size == 1 else 'sr'), size=size, src=EA('imm', value=imm))
                raise DecodeError('bad imm to sr')
            dst = _ea(r, mode, reg, size)
            return Insn(addr, ops[kind], size=size, src=EA('imm', value=imm), dst=dst)
        raise DecodeError(f'line0 {w:04x}')

    if hi in (1, 2, 3):
        size = MOVE_SZ[hi]
        src = _ea(r, mode, reg, size)
        dmode = (w >> 6) & 7
        dst = _ea(r, dmode, rx, size)
        if dmode == 1:
            if size == 1: raise DecodeError('movea.b')
            return Insn(addr, 'movea', size=size, src=src, dst=dst)
        return Insn(addr, 'move', size=size, src=src, dst=dst)

    if hi == 4:
        if (w & 0xf1c0) == 0x41c0:
            return Insn(addr, 'lea', size=4, src=_ea(r, mode, reg, 4), dst=EA('areg', rx))
        if (w & 0xf1c0) == 0x4180:
            return Insn(addr, 'chk', size=2, src=_ea(r, mode, reg, 2), dst=EA('dreg', rx))
        sub = (w >> 8) & 0xf
        if sub == 0x0:
            if ss == 3: return Insn(addr, 'move_from_sr', size=2, dst=_ea(r, mode, reg, 2))
            return Insn(addr, 'negx', size=SZ[ss], dst=_ea(r, mode, reg, SZ[ss]))
        if sub == 0x2:
            if ss == 3: raise DecodeError('move from ccr (010+)')
            return Insn(addr, 'clr', size=SZ[ss], dst=_ea(r, mode, reg, SZ[ss]))
        if sub == 0x4:
            if ss == 3: return Insn(addr, 'move_to_ccr', size=2, src=_ea(r, mode, reg, 2))
            return Insn(addr, 'neg', size=SZ[ss], dst=_ea(r, mode, reg, SZ[ss]))
        if sub == 0x6:
            if ss == 3: return Insn(addr, 'move_to_sr', size=2, src=_ea(r, mode, reg, 2))
            return Insn(addr, 'not', size=SZ[ss], dst=_ea(r, mode, reg, SZ[ss]))
        if sub == 0x8:
            if ss == 0: return Insn(addr, 'nbcd', size=1, dst=_ea(r, mode, reg, 1))
            if ss == 1:
                if mode == 0: return Insn(addr, 'swap', size=4, dst=EA('dreg', reg))
                return Insn(addr, 'pea', size=4, src=_ea(r, mode, reg, 4))
            if mode == 0: return Insn(addr, 'ext', size=2 if ss == 2 else 4, dst=EA('dreg', reg))
        if sub in (0x8, 0xc) and ss in (2, 3):
            size = 4 if ss == 3 else 2
            mask = r.u16()
            ea = _ea(r, mode, reg, size)
            return Insn(addr, 'movem_to_reg' if sub == 0xc else 'movem_to_mem', size=size, dst=ea, mask=mask)
        if sub == 0xa:
            if w == 0x4afc: return Insn(addr, 'illegal')
            if ss == 3: return Insn(addr, 'tas', size=1, dst=_ea(r, mode, reg, 1))
            return Insn(addr, 'tst', size=SZ[ss], dst=_ea(r, mode, reg, SZ[ss]))
        if sub == 0xe:
            if (w & 0xfff0) == 0x4e40: return Insn(addr, 'trap', vector=w & 0xf)
            if (w & 0xfff8) == 0x4e50: return Insn(addr, 'link', dst=EA('areg', reg), disp=s16(r.u16()))
            if (w & 0xfff8) == 0x4e58: return Insn(addr, 'unlk', dst=EA('areg', reg))
            if (w & 0xfff8) == 0x4e60: return Insn(addr, 'move_to_usp', src=EA('areg', reg))
            if (w & 0xfff8) == 0x4e68: return Insn(addr, 'move_from_usp', dst=EA('areg', reg))
            simple = {0x4e70: 'reset', 0x4e71: 'nop', 0x4e73: 'rte', 0x4e75: 'rts', 0x4e76: 'trapv', 0x4e77: 'rtr'}
            if w in simple: return Insn(addr, simple[w])
            if w == 0x4e72: return Insn(addr, 'stop', imm=r.u16())
            if ss in (2, 3):
                ea = _ea(r, mode, reg, 4)
                op = 'jsr' if ss == 2 else 'jmp'
                tgt = (ea.value & 0xffffff) if ea.kind in ('absw', 'absl', 'pcdisp') else None
                return Insn(addr, op, src=ea, target=tgt)
        raise DecodeError(f'line4 {w:04x}')

    if hi == 5:
        if ss == 3:
            cond = CC[(w >> 8) & 0xf]
            if mode == 1:
                disp = s16(r.u16())
                return Insn(addr, 'dbcc', cond=cond, dst=EA('dreg', reg), target=(addr + 2 + disp) & 0xffffffff)
            return Insn(addr, 'scc', cond=cond, size=1, dst=_ea(r, mode, reg, 1))
        q = rx or 8
        size = SZ[ss]
        dst = _ea(r, mode, reg, size)
        op = 'subq' if w & 0x100 else 'addq'
        return Insn(addr, op, size=size, src=EA('imm', value=q), dst=dst)

    if hi == 6:
        c = (w >> 8) & 0xf
        d = w & 0xff
        if d == 0: d = s16(r.u16())
        elif d == 0xff: raise DecodeError('bcc.l (020+)')
        else: d = s8(d)
        tgt = (addr + 2 + d) & 0xffffffff
        if c == 0: return Insn(addr, 'bra', target=tgt)
        if c == 1: return Insn(addr, 'bsr', target=tgt)
        return Insn(addr, 'bcc', cond=CC[c], target=tgt)

    if hi == 7:
        if w & 0x100: raise DecodeError('line7')
        return Insn(addr, 'moveq', size=4, src=EA('imm', value=s8(w & 0xff) & 0xffffffff), dst=EA('dreg', rx))

    if hi in (8, 0xc):
        opm = (w >> 6) & 7
        if opm == 3: return Insn(addr, 'divu' if hi == 8 else 'mulu', size=2, src=_ea(r, mode, reg, 2), dst=EA('dreg', rx))
        if opm == 7: return Insn(addr, 'divs' if hi == 8 else 'muls', size=2, src=_ea(r, mode, reg, 2), dst=EA('dreg', rx))
        if (w & 0x1f0) == 0x100:
            op = 'sbcd' if hi == 8 else 'abcd'
            if w & 8: return Insn(addr, op, size=1, src=EA('predec', reg), dst=EA('predec', rx))
            return Insn(addr, op, size=1, src=EA('dreg', reg), dst=EA('dreg', rx))
        if hi == 0xc and (w & 0x130) == 0x100:
            m = (w >> 3) & 0x1f
            if m == 0x08: return Insn(addr, 'exg', src=EA('dreg', rx), dst=EA('dreg', reg))
            if m == 0x09: return Insn(addr, 'exg', src=EA('areg', rx), dst=EA('areg', reg))
            if m == 0x11: return Insn(addr, 'exg', src=EA('dreg', rx), dst=EA('areg', reg))
            raise DecodeError('exg')
        op = 'or' if hi == 8 else 'and'
        size = SZ[ss]
        if opm & 4:
            return Insn(addr, op, size=size, src=EA('dreg', rx), dst=_ea(r, mode, reg, size))
        return Insn(addr, op, size=size, src=_ea(r, mode, reg, size), dst=EA('dreg', rx))

    if hi in (9, 0xd):
        base = 'sub' if hi == 9 else 'add'
        opm = (w >> 6) & 7
        if opm in (3, 7):
            size = 2 if opm == 3 else 4
            return Insn(addr, base + 'a', size=size, src=_ea(r, mode, reg, size), dst=EA('areg', rx))
        size = SZ[ss]
        if opm & 4 and mode in (0, 1):
            if mode == 0: return Insn(addr, base + 'x', size=size, src=EA('dreg', reg), dst=EA('dreg', rx))
            return Insn(addr, base + 'x', size=size, src=EA('predec', reg), dst=EA('predec', rx))
        if opm & 4:
            return Insn(addr, base, size=size, src=EA('dreg', rx), dst=_ea(r, mode, reg, size))
        return Insn(addr, base, size=size, src=_ea(r, mode, reg, size), dst=EA('dreg', rx))

    if hi == 0xb:
        opm = (w >> 6) & 7
        if opm in (3, 7):
            size = 2 if opm == 3 else 4
            return Insn(addr, 'cmpa', size=size, src=_ea(r, mode, reg, size), dst=EA('areg', rx))
        size = SZ[ss]
        if opm & 4:
            if mode == 1: return Insn(addr, 'cmpm', size=size, src=EA('postinc', reg), dst=EA('postinc', rx))
            return Insn(addr, 'eor', size=size, src=EA('dreg', rx), dst=_ea(r, mode, reg, size))
        return Insn(addr, 'cmp', size=size, src=_ea(r, mode, reg, size), dst=EA('dreg', rx))

    if hi == 0xe:
        if ss == 3:                                       # memory shift, word, by 1
            kind = (w >> 9) & 3
            op = ['as', 'ls', 'rox', 'ro'][kind] + ('l' if w & 0x100 else 'r')
            return Insn(addr, op, size=2, src=EA('imm', value=1), dst=_ea(r, mode, reg, 2))
        kind = (w >> 3) & 3
        op = ['as', 'ls', 'rox', 'ro'][kind] + ('l' if w & 0x100 else 'r')
        size = SZ[ss]
        if w & 0x20: cnt = EA('dreg', rx)
        else: cnt = EA('imm', value=rx or 8)
        return Insn(addr, op, size=size, src=cnt, dst=EA('dreg', reg))

    raise DecodeError(f'line {hi:x} {w:04x}')
