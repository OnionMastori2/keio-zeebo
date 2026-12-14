"""Keio static recompiler: 68000 machine code -> C.

Each program block (one CPU half of a program file) becomes one C function
    uint32_t <name>(M68K *c, uint32_t pc)
that starts executing at `pc` and returns the PC at which execution left the compiled code
(a jump outside the block, an address that was not discovered statically, or the time budget running out).
The host loop then decides what runs next (another compiled block, a HLE stub for BIOS/kernel code, an interrupt).

Usage:
    python3 -I recomp68k.py <binary> <load address> <function name> <out.c> [extra entry addresses...]
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from m68k_decode import decode, DecodeError, EA, CC

BITS = {1: 8, 2: 16, 4: 32}
MASK = {1: '0xffu', 2: '0xffffu', 4: '0xffffffffu'}
RD = {1: 'RD8', 2: 'RD16', 4: 'RD32'}
WR = {1: 'WR8', 2: 'WR16', 4: 'WR32'}
CYC = 8   # rough per-instruction cost used for the time budget


class Program:
    def __init__(self, data, base, entries):
        self.data, self.base = data, base
        self.end = base + len(data)
        self.insns = {}
        self.leaders = set()
        self.external = set()      # static targets outside this block
        self.errors = {}
        self.indirect = []         # instructions whose target is only known at run time
        self.tables, self.tables_done = {}, set()
        self._discover(entries)

    def mem(self, a, n):
        o = a - self.base
        if o < 0 or o + n > len(self.data):
            raise DecodeError(f'read outside block at {a:06x}')
        return self.data[o:o + n]

    def inside(self, a):
        return self.base <= a < self.end

    def _discover(self, entries):
        self.leaders.update(entries)
        work = list(entries)
        while True:
            self._walk(work)
            work = self._jump_tables()
            if not work:
                break

    def _jump_tables(self):
        """Resolve `lea TABLE,An / movea.l d(An,Xn),Am / jsr|jmp (Am)` jump tables."""
        import struct
        new = []
        addrs = sorted(self.insns)
        pos = {a: k for k, a in enumerate(addrs)}
        for i in list(self.indirect):
            if i.addr in self.tables_done:
                continue
            if i.src.kind == 'pcindex':          # jsr/jmp tbl(pc,dN): a table of branch instructions
                self.tables_done.add(i.addr)
                a, n = i.src.value & 0xffffff, 0
                while self.inside(a):
                    try:
                        b = decode(self.mem, a)
                    except DecodeError:
                        break
                    if b.op not in ('bra', 'jmp') or b.target is None:
                        break
                    if a not in self.leaders:
                        self.leaders.add(a)
                        new.append(a)
                    a += b.length
                    n += 1
                self.tables[i.addr] = (i.src.value, n)
                continue
            if i.src.kind != 'ind':
                continue
            k = pos[i.addr]
            back = [self.insns[addrs[j]] for j in range(max(0, k - 6), k)]
            load = next((b for b in reversed(back) if b.op == 'movea' and b.dst.reg == i.src.reg
                         and b.src.kind == 'index'), None)
            if load is None:
                continue
            lea = next((b for b in reversed(back) if b.op == 'lea' and b.dst.reg == load.src.reg
                        and b.src.kind in ('absl', 'absw', 'pcdisp')), None)
            if lea is None:
                continue
            table = (lea.src.value & 0xffffff) + load.src.disp
            self.tables_done.add(i.addr)
            n = 0
            while self.inside(table + 4 * n + 3):
                t = struct.unpack('>I', self.mem(table + 4 * n, 4))[0] & 0xffffff
                if not self.inside(t) or t & 1:
                    break
                if t not in self.leaders:
                    self.leaders.add(t)
                    new.append(t)
                n += 1
            self.tables[i.addr] = (table, n)
        return new

    def _walk(self, work):
        while work:
            a = work.pop()
            while a not in self.insns:
                if not self.inside(a):
                    self.external.add(a)
                    break
                try:
                    i = decode(self.mem, a)
                except DecodeError as e:
                    self.errors[a] = str(e)
                    break
                self.insns[a] = i
                nxt = a + i.length
                tgt = i.target
                if tgt is not None:
                    if self.inside(tgt):
                        self.leaders.add(tgt)
                        work.append(tgt)
                    else:
                        self.external.add(tgt)
                elif i.op in ('jmp', 'jsr'):
                    self.indirect.append(i)
                if i.op in ('bsr', 'jsr', 'trap', 'stop', 'move_to_sr', 'and_to_sr', 'or_to_sr', 'eor_to_sr',
                            'divu', 'divs', 'chk', 'trapv'):
                    self.leaders.add(nxt)      # execution resumes here after a return / exception
                if i.op in ('bcc', 'dbcc'):
                    self.leaders.add(nxt)
                if not i.falls_through:
                    break
                a = nxt


# port hooks: block -> addresses where the generated code calls port_hook(c, addr) first.
# A nonzero return leaves the block with c->pc as the next address.
HOOKS = {
    'TITLE_main': [0xff36b4, 0xff36e8, 0xff3788, 0xff3852, 0xff3a80, 0xff3b38, 0xff3b9c, 0xff3bbc],
}
# opening movie: chunk taken / sector stored (keeps the CD stream from overrunning a late chunk)
HOOKS['DEMO2_sub'] = [0xb390, 0xbd4c]
# in-game pause (identical code in every stage program)
for _k in ('KEIO1', 'KEIO2', 'KEIO3', 'KEIO3B', 'KEIO4', 'KEIO5', 'KEIO6', 'KEIO7'):
    HOOKS[_k + '_main'] = [0xff6054, 0xff606e, 0xff607a]


class Emitter:
    def __init__(self, prog, name):
        self.p, self.name = prog, name
        self.hooks = set(HOOKS.get(name[4:] if name.startswith('blk_') else name, []))
        self.out = []
        self.pending = 0

    def w(self, s):
        self.out.append('    ' + s)

    # ---------- operands ----------
    def xreg(self, ea):
        r = int(ea.xreg[1])
        base = f'c->d[{r}]' if ea.xreg[0] == 'd' else f'c->a[{r}]'
        return base if ea.xlong else f'SX16({base})'

    def addr(self, ea, size, var):
        """Emit code that leaves the operand's address in `var`; returns the C expression for it."""
        k, r = ea.kind, ea.reg
        if k == 'ind': return f'c->a[{r}]'
        if k == 'postinc':
            step = 2 if (size == 1 and r == 7) else size
            self.w(f'{var} = c->a[{r}]; c->a[{r}] += {step};')
            return var
        if k == 'predec':
            step = 2 if (size == 1 and r == 7) else size
            self.w(f'c->a[{r}] -= {step}; {var} = c->a[{r}];')
            return var
        if k == 'disp': return f'(c->a[{r}] + {ea.disp})'
        if k == 'index': return f'(c->a[{r}] + {ea.disp} + {self.xreg(ea)})'
        if k in ('absw', 'absl', 'pcdisp'): return f'0x{ea.value & 0xffffffff:x}u'
        if k == 'pcindex': return f'(0x{ea.value:x}u + {self.xreg(ea)})'
        raise DecodeError(f'no address for {k}')

    def read(self, ea, size, var):
        k = ea.kind
        if k == 'dreg': return f'(c->d[{ea.reg}] & {MASK[size]})'
        if k == 'areg': return f'(c->a[{ea.reg}] & {MASK[size]})'
        if k == 'imm': return f'0x{ea.value & 0xffffffff:x}u'
        a = self.addr(ea, size, var)
        return f'{RD[size]}({a})'

    def write_reg(self, ea, size, val):
        if ea.kind == 'dreg':
            if size == 4: self.w(f'c->d[{ea.reg}] = {val};')
            else: self.w(f'c->d[{ea.reg}] = (c->d[{ea.reg}] & ~{MASK[size]}) | (({val}) & {MASK[size]});')
        elif ea.kind == 'areg':
            self.w(f'c->a[{ea.reg}] = {val};')
        else:
            raise DecodeError('write_reg on memory')

    def rmw_begin(self, ea, size):
        """Read-modify-write destination: returns (value expr, writer function)."""
        if ea.kind in ('dreg', 'areg'):
            return self.read(ea, size, None), lambda v: self.write_reg(ea, size, v)
        a = self.addr(ea, size, 'ea')
        if a != 'ea':
            self.w(f'ea = {a};')
        return f'{RD[size]}(ea)', lambda v: self.w(f'{WR[size]}(ea, {v});')

    def write(self, ea, size, val):
        if ea.kind in ('dreg', 'areg'):
            self.write_reg(ea, size, val)
        else:
            a = self.addr(ea, size, 'ea')
            self.w(f'{WR[size]}({a}, {val});')

    # ---------- control flow ----------
    def flush_cycles(self):
        if self.pending:
            self.w(f'c->cycles -= {self.pending};')
            self.pending = 0

    def goto(self, target):
        self.flush_cycles()
        if target in self.p.leaders and target in self.p.insns:
            self.w(f'if (c->cycles <= 0) {{ c->pc = 0x{target:x}u; return 0x{target:x}u; }} goto L_{target:x};')
        else:
            self.w(f'c->pc = 0x{target:x}u; return 0x{target:x}u;')

    def goto_dyn(self, expr):
        self.flush_cycles()
        self.w(f'pc = {expr}; goto dispatch;')

    def push32(self, val):
        self.w(f'c->a[7] -= 4; WR32(c->a[7], {val});')

    # ---------- instructions ----------
    def insn(self, i):
        op, sz, s, d = i.op, i.size, i.src, i.dst
        nxt = i.addr + i.length
        bits = BITS.get(sz, 32)
        self.pending += CYC

        if op == 'move':
            v = self.read(s, sz, 'ea2')
            self.w(f't = {v};')
            self.write(d, sz, 't')
            self.w(f'rt_logic(c, t, {bits});')
        elif op == 'movea':
            v = self.read(s, sz, 'ea2')
            self.w(f'c->a[{d.reg}] = {"SX16(" + v + ")" if sz == 2 else v};')
        elif op == 'moveq':
            self.w(f'c->d[{d.reg}] = 0x{s.value:x}u; rt_logic(c, 0x{s.value:x}u, 32);')
        elif op == 'lea':
            self.w(f'c->a[{d.reg}] = {self.addr(s, 4, "ea2")};')
        elif op == 'pea':
            self.w(f't = {self.addr(s, 4, "ea2")};')
            self.push32('t')
        elif op == 'clr':
            self.write(d, sz, '0')
            self.w('c->n = 0; c->z = 1; c->v = 0; c->c = 0;')
        elif op == 'tst':
            self.w(f't = {self.read(d, sz, "ea")}; rt_logic(c, t, {bits});')
        elif op in ('add', 'sub', 'addq', 'subq'):
            base = op[:3]
            if d.kind == 'areg':     # addq/subq to An: whole register, no flags
                self.w(f'c->a[{d.reg}] {"+" if base == "add" else "-"}= 0x{s.value:x}u;')
            else:
                self.w(f's = {self.read(s, sz, "ea2")};')
                v, wr = self.rmw_begin(d, sz)
                self.w(f'r = rt_{base}(c, s, {v}, {bits}, 1);')
                wr('r')
        elif op in ('adda', 'suba'):
            v = self.read(s, sz, 'ea2')
            if sz == 2: v = f'SX16({v})'
            self.w(f'c->a[{d.reg}] {"+" if op == "adda" else "-"}= {v};')
        elif op in ('addx', 'subx'):
            self.w(f's = {self.read(s, sz, "ea2")};')
            v, wr = self.rmw_begin(d, sz)
            self.w(f'r = rt_{op}(c, s, {v}, {bits});')
            wr('r')
        elif op == 'cmp':
            self.w(f's = {self.read(s, sz, "ea2")};')
            self.w(f'rt_sub(c, s, {self.read(d, sz, "ea")}, {bits}, 0);')
        elif op == 'cmpa':
            v = self.read(s, sz, 'ea2')
            if sz == 2: v = f'SX16({v})'
            self.w(f'rt_sub(c, {v}, c->a[{d.reg}], 32, 0);')
        elif op == 'cmpm':
            self.w(f's = {self.read(s, sz, "ea2")};')
            self.w(f'rt_sub(c, s, {self.read(d, sz, "ea")}, {bits}, 0);')
        elif op in ('and', 'or', 'eor'):
            cop = {'and': '&', 'or': '|', 'eor': '^'}[op]
            self.w(f's = {self.read(s, sz, "ea2")};')
            v, wr = self.rmw_begin(d, sz)
            self.w(f'r = (s {cop} {v}) & {MASK[sz]};')
            wr('r')
            self.w(f'rt_logic(c, r, {bits});')
        elif op in ('and_to_ccr', 'or_to_ccr', 'eor_to_ccr', 'and_to_sr', 'or_to_sr', 'eor_to_sr'):
            cop = {'and': '&', 'or': '|', 'eor': '^'}[op.split('_')[0]]
            if op.endswith('ccr'):
                self.w(f'rt_set_ccr(c, (rt_get_sr(c) {cop} 0x{s.value:x}u) & 0x1f);')
            else:
                self.w(f'rt_set_sr(c, (rt_get_sr(c) {cop} 0x{s.value:x}u) & 0xa71f);')
                self.end_after_sr(nxt)
        elif op == 'not':
            v, wr = self.rmw_begin(d, sz)
            self.w(f'r = ~{v} & {MASK[sz]};')
            wr('r')
            self.w(f'rt_logic(c, r, {bits});')
        elif op == 'neg':
            v, wr = self.rmw_begin(d, sz)
            self.w(f'r = rt_sub(c, {v}, 0, {bits}, 1);')
            wr('r')
        elif op == 'negx':
            v, wr = self.rmw_begin(d, sz)
            self.w(f'r = rt_subx(c, {v}, 0, {bits});')
            wr('r')
        elif op == 'ext':
            if sz == 2:
                self.w(f'r = SX8(c->d[{d.reg}]) & 0xffffu; c->d[{d.reg}] = (c->d[{d.reg}] & 0xffff0000u) | r; rt_logic(c, r, 16);')
            else:
                self.w(f'r = SX16(c->d[{d.reg}]); c->d[{d.reg}] = r; rt_logic(c, r, 32);')
        elif op == 'swap':
            self.w(f'r = (c->d[{d.reg}] << 16) | (c->d[{d.reg}] >> 16); c->d[{d.reg}] = r; rt_logic(c, r, 32);')
        elif op in ('btst', 'bchg', 'bclr', 'bset'):
            if s.kind == 'imm': bit = f'{s.value & (31 if d.kind == "dreg" else 7)}u'
            else: bit = f'(c->d[{s.reg}] & {31 if d.kind == "dreg" else 7})'
            if op == 'btst':
                self.w(f'c->z = (({self.read(d, sz, "ea")} >> {bit}) & 1) == 0;')
            else:
                v, wr = self.rmw_begin(d, sz)
                self.w(f't = {v}; s = 1u << {bit}; c->z = (t & s) == 0;')
                expr = {'bchg': 't ^ s', 'bclr': 't & ~s', 'bset': 't | s'}[op]
                wr(f'({expr})')
        elif op in ('asl', 'asr', 'lsl', 'lsr', 'roxl', 'roxr', 'rol', 'ror'):
            kind = {'as': 0, 'ls': 1, 'rox': 2, 'ro': 3}[op[:-1]]
            left = 1 if op.endswith('l') else 0
            cnt = f'{s.value}u' if s.kind == 'imm' else f'(c->d[{s.reg}] & 63)'
            v, wr = self.rmw_begin(d, sz)
            self.w(f'r = rt_shift(c, {kind}, {left}, {v}, {cnt}, {bits});')
            wr('r')
        elif op in ('mulu', 'muls'):
            v = self.read(s, 2, 'ea2')
            if op == 'mulu':
                self.w(f'r = (c->d[{d.reg}] & 0xffffu) * ({v});')
            else:
                self.w(f'r = (uint32_t)((int32_t)(int16_t)c->d[{d.reg}] * (int32_t)(int16_t)({v}));')
            self.w(f'c->d[{d.reg}] = r; rt_logic(c, r, 32);')
        elif op in ('divu', 'divs'):
            v = self.read(s, 2, 'ea2')
            self.w(f'if (!rt_{op}(c, &c->d[{d.reg}], (uint16_t)({v}))) {{')
            self.flush_cycles()
            self.w(f'    pc = rt_exception(c, 5, 0x{nxt:x}u); goto dispatch; }}')
        elif op in ('movem_to_mem', 'movem_to_reg'):
            self.movem(i)
        elif op == 'scc':
            self.write(d, 1, f'(rt_cond(c, {CC.index(i.cond)}) ? 0xffu : 0)')
        elif op == 'exg':
            ra = f'c->{s.kind[0]}[{s.reg}]'
            rb = f'c->{d.kind[0]}[{d.reg}]'
            self.w(f't = {ra}; {ra} = {rb}; {rb} = t;')
        elif op == 'link':
            self.push32(f'c->a[{d.reg}]')
            self.w(f'c->a[{d.reg}] = c->a[7]; c->a[7] += {i.extra["disp"]};')
        elif op == 'unlk':
            self.w(f'c->a[7] = c->a[{d.reg}]; c->a[{d.reg}] = RD32(c->a[7]); c->a[7] += 4;')
        elif op == 'move_from_sr':
            self.write(d, 2, 'rt_get_sr(c)')
        elif op == 'move_to_ccr':
            self.w(f'rt_set_ccr(c, {self.read(s, 2, "ea2")});')
        elif op == 'move_to_sr':
            self.w(f'rt_set_sr(c, {self.read(s, 2, "ea2")});')
            self.end_after_sr(nxt)
        elif op == 'move_to_usp':
            self.w(f'c->osp = c->a[{s.reg}];')
        elif op == 'move_from_usp':
            self.w(f'c->a[{d.reg}] = c->osp;')
        elif op == 'tas':
            v, wr = self.rmw_begin(d, 1)
            self.w(f't = {v}; rt_logic(c, t, 8);')
            wr('(t | 0x80)')
        elif op == 'chk':
            v = self.read(s, 2, 'ea2')
            self.w(f'if ((int16_t)c->d[{d.reg}] < 0 || (int16_t)c->d[{d.reg}] > (int16_t)({v})) {{')
            self.w(f'    c->n = (int16_t)c->d[{d.reg}] < 0; pc = rt_exception(c, 6, 0x{nxt:x}u); goto dispatch; }}')
        elif op in ('abcd', 'sbcd'):
            self.w(f's = {self.read(s, 1, "ea2")};')
            v, wr = self.rmw_begin(d, 1)
            self.w(f'r = rt_{op}(c, (uint8_t)s, (uint8_t){v});')
            wr('r')
        elif op == 'nbcd':
            v, wr = self.rmw_begin(d, 1)
            self.w(f'r = rt_sbcd(c, (uint8_t){v}, 0);')
            wr('r')
        elif op == 'movep_to_mem':
            a = f'(c->a[{d.reg}] + {d.disp})'
            n = sz
            for k in range(n):
                self.w(f'WR8({a} + {2 * k}, c->d[{s.reg}] >> {8 * (n - 1 - k)});')
        elif op == 'movep_from_mem':
            a = f'(c->a[{s.reg}] + {s.disp})'
            parts = ' | '.join(f'((uint32_t)RD8({a} + {2 * k}) << {8 * (sz - 1 - k)})' for k in range(sz))
            self.write_reg(d, sz, f'({parts})')
        elif op == 'nop' or op == 'reset':
            pass
        elif op == 'trapv':
            self.w(f'if (c->v) {{ pc = rt_exception(c, 7, 0x{nxt:x}u); goto dispatch; }}')
        # ----- control flow -----
        elif op == 'bra':
            self.goto(i.target)
            return
        elif op == 'bcc':
            self.w(f'if (rt_cond(c, {CC.index(i.cond)})) {{')
            self.goto(i.target)
            self.w('}')
        elif op == 'dbcc':
            self.w(f'if (!rt_cond(c, {CC.index(i.cond)})) {{')
            self.w(f'    t = (c->d[{d.reg}] - 1) & 0xffffu; c->d[{d.reg}] = (c->d[{d.reg}] & 0xffff0000u) | t;')
            self.w('    if (t != 0xffffu) {')
            self.goto(i.target)
            self.w('}}')
        elif op in ('bsr', 'jsr'):
            if i.target is not None:
                self.push32(f'0x{nxt:x}u')
                self.goto(i.target)
            else:
                self.w(f't = {self.addr(s, 4, "ea2")};')
                self.push32(f'0x{nxt:x}u')
                self.goto_dyn('t')
            return
        elif op == 'jmp':
            if i.target is not None:
                self.goto(i.target)
            else:
                self.goto_dyn(self.addr(s, 4, 'ea2'))
            return
        elif op == 'rts':
            self.w('t = RD32(c->a[7]); c->a[7] += 4;')
            self.goto_dyn('t')
            return
        elif op == 'rtr':
            self.w('rt_set_ccr(c, RD16(c->a[7])); t = RD32(c->a[7] + 2); c->a[7] += 6;')
            self.goto_dyn('t')
            return
        elif op == 'rte':
            self.w('s = RD16(c->a[7]); t = RD32(c->a[7] + 2); c->a[7] += 6; rt_set_sr(c, s);')
            self.flush_cycles()
            self.w('c->pc = t; return t;')    # let the host re-check interrupts
            return
        elif op == 'trap':
            self.flush_cycles()
            self.w(f'c->pc = 0x{i.addr:x}u; return RT_TRAP_BASE + {i.extra["vector"]};')
            return
        elif op == 'stop':
            self.flush_cycles()
            self.w(f'rt_set_sr(c, 0x{i.extra["imm"]:x}); c->halted = 1; c->pc = 0x{nxt:x}u; return 0x{nxt:x}u;')
            return
        elif op == 'illegal':
            self.flush_cycles()
            self.w(f'c->pc = 0x{i.addr:x}u; return RT_FAULT;')
            return
        else:
            raise DecodeError(f'no emitter for {op}')

    def end_after_sr(self, nxt):
        """A write to SR may unmask interrupts: give the host a chance to deliver them."""
        self.flush_cycles()
        self.w(f'c->pc = 0x{nxt:x}u; return 0x{nxt:x}u;')
        self.terminated = True

    def movem(self, i):
        sz, ea, mask = i.size, i.dst, i.extra['mask']
        regs = [f'c->d[{k}]' for k in range(8)] + [f'c->a[{k}]' for k in range(8)]
        if i.op == 'movem_to_mem':
            if ea.kind == 'predec':
                self.w(f'ea = c->a[{ea.reg}];')
                for k in range(15, -1, -1):
                    if mask & (1 << (15 - k)):
                        self.w(f'ea -= {sz}; {WR[sz]}(ea, {regs[k]});')
                self.w(f'c->a[{ea.reg}] = ea;')
            else:
                self.w(f'ea = {self.addr(ea, sz, "ea")};')
                for k in range(16):
                    if mask & (1 << k):
                        self.w(f'{WR[sz]}(ea, {regs[k]}); ea += {sz};')
        else:
            if ea.kind == 'postinc':
                self.w(f'ea = c->a[{ea.reg}];')
            else:
                self.w(f'ea = {self.addr(ea, sz, "ea")};')
            for k in range(16):
                if mask & (1 << k):
                    v = f'{RD[sz]}(ea)'
                    if sz == 2: v = f'SX16({v})'
                    self.w(f'{regs[k]} = {v}; ea += {sz};')
            if ea.kind == 'postinc':
                self.w(f'c->a[{ea.reg}] = ea;')

    # ---------- whole function ----------
    def emit(self):
        p = self.p
        o = self.out
        o.append(f'uint32_t {self.name}(M68K *c, uint32_t pc)')
        o.append('{')
        o.append('    uint32_t ea, ea2, t, s, r;')
        o.append('    (void)ea; (void)ea2; (void)t; (void)s; (void)r;')
        o.append('dispatch:')
        o.append('    switch (pc) {')
        for a in sorted(x for x in p.leaders if x in p.insns):
            o.append(f'    case 0x{a:x}u: goto L_{a:x};')
        o.append('    default: c->pc = pc; return pc;')
        o.append('    }')
        addrs = sorted(p.insns)
        prev_falls = None
        for idx, a in enumerate(addrs):
            i = p.insns[a]
            if prev_falls is not None and prev_falls != a:
                self.goto(prev_falls)
            if a in p.leaders:
                self.flush_cycles()
                o.append(f'L_{a:x}: RT_TRACE(c, 0x{a:x}u);')
                if a in self.hooks:
                    o.append(f'    if (port_hook(c, 0x{a:x}u)) return c->pc;')
            o.append(f'    /* {i} */')
            self.terminated = False
            try:
                self.insn(i)
            except DecodeError as e:
                self.flush_cycles()
                self.w(f'c->pc = 0x{a:x}u; return RT_FAULT;  /* {e} */')
                prev_falls = None
                continue
            nxt = a + i.length
            if self.terminated or not i.falls_through or i.op in ('bsr', 'jsr', 'rte', 'trap', 'stop'):
                prev_falls = None
            else:
                prev_falls = nxt
        if prev_falls is not None:
            self.goto(prev_falls)
        o.append('}')
        return '\n'.join(o)


def compile_block(data, base, name, entries):
    prog = Program(data, base, entries)
    em = Emitter(prog, name)
    code = em.emit()
    return prog, code


HEADER = '/* generated by recomp68k.py - do not edit */\n#include "m68k_rt.h"\n#define RT_FAULT 0xfffffffeu\n#define RT_TRAP_BASE 0xffffff00u\n\n'

if __name__ == '__main__':
    src, base, name, out = sys.argv[1:5]
    base = int(base, 16)
    data = open(src, 'rb').read()
    entries = [base + 8] + [int(x, 16) for x in sys.argv[5:]]
    prog, code = compile_block(data, base, name, entries)
    open(out, 'w').write(HEADER + code + '\n')
    print(f'{name}: {len(prog.insns)} insns, {len(prog.leaders)} leaders, '
          f'{len(prog.indirect)} indirect jumps, external {sorted(hex(x) for x in prog.external)}, errors {len(prog.errors)}')
