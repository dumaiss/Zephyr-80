#!/usr/bin/env python3
"""Refuse a firmware in which a call overwrites variables its caller still needs.

XC8 gives the variables of non-reentrant functions fixed addresses, and lets
two functions share an address when neither can run inside the other.  It works
that out from the call graph.  TinyUSB calls through tables of function
pointers, which XC8 does not follow when it lays out memory, so a function can
end up sharing memory with one that it calls.  The program builds, and a
pointer or an index changes its value across a call.

This reads the assembly listing and the symbol file of the finished build.  For
every call it takes the variables of the caller that are read again after the
call before they are written, and looks whether the callee, or anything below
it, writes there.

The cure is storage that is never shared: a `static` variable that holds the
value across the call.  See docs/XC8-PATCHES.md.

  check_overlays.py build/io_controller      (reads .s and .sym)
"""
import re
import sys

# The shared variables lie in general RAM above the access bank.  The first
# bytes are the compiler's own temporaries, which no function expects to keep.
FIRST, LAST = 0x521, 0x900
RESULT_BYTES = 4                # a callee's result area is meant to change

WRITES = {'movwf', 'clrf', 'setf'}
CHANGES = {'incf', 'decf', 'addwf', 'addwfc', 'subwf', 'subwfb', 'subfwb',
           'iorwf', 'andwf', 'xorwf', 'rlcf', 'rrcf', 'rlncf', 'rrncf',
           'swapf', 'comf', 'negf', 'bsf', 'bcf', 'btg', 'decfsz', 'incfsz',
           'dcfsnz', 'infsnz'}
READS = {'movf', 'cpfseq', 'cpfsgt', 'cpfslt', 'tstfsz', 'btfsc', 'btfss', 'mulwf'}
SKIPS = {'btfsc', 'btfss', 'cpfseq', 'cpfsgt', 'cpfslt', 'tstfsz', 'decfsz',
         'incfsz', 'dcfsnz', 'infsnz'}
BRANCHES = {'goto', 'bra', 'bz', 'bnz', 'bc', 'bnc', 'bn', 'bnn', 'bov', 'bnov'}
CALLS = {'call', 'rcall'}
DIRECTIVES = re.compile(r"(line|file|global|GLOBAL|psect|callstack|signat|opt|if|endif)\b")


def read_symbols(path):
    table = {}
    for line in open(path, errors="replace"):
        f = line.split()
        if len(f) == 5 and re.fullmatch('[0-9A-F]+', f[1]):
            table.setdefault(f[0], int(f[1], 16))
    return table


def read_listing(path):
    """The instructions of each function, and the calls XC8 lists for it
    (those include the possible targets of function pointers)."""
    code, calls = {}, {}
    current = header = None
    in_calls = armed = False
    for line in open(path, errors="replace"):
        line = line.rstrip("\n")
        m = re.match(r";; \*+ function (\S+) \*+", line)
        if m:
            header, in_calls = m.group(1), False
            calls.setdefault(header, set())
            continue
        if header and line.startswith(";;"):
            if "This function calls:" in line:
                in_calls = True
            elif "This function is called by" in line:
                in_calls = False
            elif in_calls:
                m = re.match(r";;\t\t(_\S+)", line)
                if m:
                    calls[header].add(m.group(1))
            continue
        if line.startswith("__ptext"):
            armed = True
        m = re.match(r"^(_[\w@$]+):", line)
        if m and armed and not current and not m.group(1).startswith("__ptext"):
            current = m.group(1)
            code[current] = []
            continue
        if re.match(r"\s*__end_of", line) and line.endswith(":"):
            current = None
            continue
        if current:
            text = re.sub(r";.*", "", line).strip()
            if text and not DIRECTIVES.match(text):
                code[current].append(text)
    return code, calls


def address(operand, symbols):
    text = re.sub(r"\^0?[0-9a-fA-F]+h", "", operand.strip())
    text = text.replace("&0ffh", "").replace("c:", "")

    def value(m):
        name = m.group(0)
        if re.fullmatch(r"[0-9][0-9a-fA-F]*h", name):
            return str(int(name[:-1], 16))
        if name.isdigit():
            return str(int(name))
        return str(symbols[name])

    try:
        text = re.sub(r"[?_A-Za-z0-9][\w@$?]*", value, text)
        result = eval(text, {"__builtins__": {}})   # sums of numbers only
        return result if isinstance(result, int) else None
    except Exception:
        return None


def split_operands(text):
    parts, depth, part = [], 0, ""
    for ch in text:
        depth += (ch == '(') - (ch == ')')
        if ch == ',' and depth == 0:
            parts.append(part)
            part = ""
        else:
            part += ch
    return parts + [part]


class Instruction:
    def __init__(self, text, symbols):
        fields = text.split(None, 1)
        self.op = fields[0].lower()
        args = split_operands(fields[1]) if len(fields) > 1 else []
        self.reads, self.writes = set(), set()
        self.target = self.callee = None
        if self.op in ('movff', 'movffl'):
            source = address(args[0], symbols)
            dest = address(args[1], symbols) if len(args) > 1 else None
            self.reads |= {source} - {None}
            self.writes |= {dest} - {None}
        elif self.op in BRANCHES:
            self.target = args[0].strip()
        elif self.op in CALLS:
            self.callee = args[0].strip()
        elif args and self.op in WRITES | CHANGES | READS:
            at = address(args[0], symbols)
            if at is not None and at >= 0x500:
                if self.op not in WRITES:
                    self.reads.add(at)
                to_w = len(args) > 1 and args[-1].strip() == 'w'
                if self.op in WRITES or (self.op in CHANGES and not to_w):
                    self.writes.add(at)


def parse(lines, symbols):
    code, labels = [], {}
    for text in lines:
        while True:
            m = re.match(r"^([\w@$?]+):\s*", text)
            if not m:
                break
            labels[m.group(1)] = len(code)
            text = text[m.end():]
        if text:
            code.append(Instruction(text, symbols))
    return code, labels


def successors(code, labels):
    n, result = len(code), []
    for i, ins in enumerate(code):
        after = set()
        if ins.op in ('goto', 'bra'):
            if ins.target in labels:
                after.add(labels[ins.target])
            elif '$' in ins.target:
                after.add(i + 1)
        elif ins.op in ('return', 'retlw', 'retfie'):
            # A call through a pointer pushes the target and "returns" to it.
            if ins.op == 'return' and any(c.op == 'push' for c in code[max(0, i - 22):i]):
                after.add(i + 1)
        else:
            after.add(i + 1)
            if ins.target in labels:
                after.add(labels[ins.target])
            if ins.op in SKIPS:
                after.add(i + 2)
            if ins.callee in labels:
                after.add(labels[ins.callee])
        result.append([x for x in after if x < n])
    return result


def needed_before(code, after):
    """For each instruction, the addresses read later before being written."""
    need = [set() for _ in range(len(code) + 1)]
    changed = True
    while changed:
        changed = False
        for i in range(len(code) - 1, -1, -1):
            out = set().union(*(need[x] for x in after[i]))
            new = (out - code[i].writes) | code[i].reads
            if new != need[i]:
                need[i], changed = new, True
    return need


def main(base):
    symbols = read_symbols(base + ".sym")
    listing, calls = read_listing(base + ".s")
    program = {f: parse(lines, symbols) for f, lines in listing.items()}
    if len(program) < 100:
        print("check_overlays: ERROR - only %d functions read; has the listing "
              "changed its format?" % len(program), file=sys.stderr)
        return 1

    writes = {f: set().union(*(i.writes for i in code)) for f, (code, _) in program.items()}
    changed = True
    while changed:
        changed = False
        for f in program:
            for g in calls.get(f, ()):
                if g in writes and not writes[g] <= writes[f]:
                    writes[f] |= writes[g]
                    changed = True

    def own_names(f, at):
        return sorted(k for k, v in symbols.items() if v <= at < v + 12 and
                      (k.startswith(f[1:] + "@") or k.startswith(f + "$")))

    faults = 0
    for f, (code, labels) in sorted(program.items()):
        after = successors(code, labels)
        need = needed_before(code, after)
        direct = {i.callee for i in code}
        for i, ins in enumerate(code):
            if ins.op not in CALLS:
                continue
            if ins.callee in program:
                callees, back = [ins.callee], i + 1
            elif ins.callee in labels:      # through a pointer
                callees = sorted(g for g in calls.get(f, ()) if g not in direct)
                back = labels[ins.callee]
            else:
                continue
            for g in callees:
                if g not in writes:
                    continue
                result = symbols.get("?" + g, 0)
                lost = (need[back] & writes[g]) - set(range(result, result + RESULT_BYTES))
                lost = [(at, own_names(f, at)) for at in sorted(lost) if FIRST <= at < LAST]
                lost = [(at, names) for at, names in lost if names]
                if lost:
                    faults += 1
                    print("  %s() loses memory to %s()%s" % (
                        f[1:], g[1:].split('@')[0],
                        "" if ins.callee in program else " (through a pointer)"), file=sys.stderr)
                    for at, names in lost:
                        print("      %03Xh: %s" % (at, " or ".join(n.split('@')[-1] for n in names)),
                              file=sys.stderr)
    if faults:
        print("check_overlays: ERROR - %d calls overwrite variables their caller "
              "still needs.\n  Hold them in static storage across the call; see "
              "docs/XC8-PATCHES.md." % faults, file=sys.stderr)
        return 1
    print("check_overlays: OK (%d functions)" % len(program))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
