#!/usr/bin/env python3
"""Make the IOPATH entries of an OpenSTA SDF file say which arc they are.

OpenSTA writes one IOPATH per timing arc set. Where a cell has a
positive-unate and a negative-unate arc set between the same two pins (XOR,
XNOR, multiplexer select, adder sum) and the liberty has no sdf_cond, both
come out as plain "(IOPATH A X ...)" entries. A simulator applies them in
order, so every state of the cell gets the delay of the last one.

The cell's Verilog model does tell the arcs apart: each conditional path has
a polarity, "if (!B) (A +=> X)" and "if (B) (A -=> X)". This script reads

  * the SDF file,
  * the arc list written by sta_arc_senses.tcl in the same OpenSTA run
    (which arc set is positive and which negative, with their delays), and
  * the Verilog cell models,

and replaces every repeated IOPATH with one "(COND <condition> (IOPATH ...))"
per Verilog path of the same polarity. The entries are matched to the arcs
by their delay values, not by their order.

The disable arc of a tristate cell, which OpenSTA 3.1 leaves out, is added by
turning the two-value IOPATH of the enable pin into the six-value form
(01 10 0z z1 1z z0). OpenSTA 3.2 writes that form itself, with the first two
values empty. A simulator uses them for the delays to X, so they are filled in
with the turn-on delays. Skip both with --keep-tristate.

Anything the script cannot resolve is left as it was and reported.

    sdf_split_arcs.py design.sdf design.arcs cells.v [more.v ...] -o fixed.sdf

The SDF file is expected in the layout OpenSTA writes: one entry per line.

Distributed under the terms of the GNU General Public License, version 2
or later, like the rest of this source tree (see COPYING).
"""

import argparse
import itertools
import re
import sys
from collections import defaultdict

POLARITY = {"positive_unate": "+", "negative_unate": "-"}


class Models(dict):
    """module name -> {(source, destination): [(polarity, condition or None)]}

    unparsed holds the modules with a specify path this script does not
    understand, so their lists of paths are not complete.
    """

    def __init__(self):
        super().__init__()
        self.unparsed = set()


# Files are read as latin-1, which accepts and keeps every byte.
def read_text(name):
    with open(name, encoding="latin-1", newline="") as fd:
        return fd.read()


COMMENT_RE = re.compile(r'"(?:[^"\\\n]|\\.)*"|//[^\n]*|/\*.*?\*/', re.S)
MODULE_RE = re.compile(r"^\s*(?:macro)?module\s+(?:([\w$]+)|\\(\S+))", re.M)


def read_models(files):
    """The specify paths of every module in the Verilog files."""
    models = Models()
    for name in files:
        # comments would confuse the statement split below
        text = COMMENT_RE.sub(
            lambda m: m.group(0) if m.group(0)[0] == '"' else " ", read_text(name))
        starts = [(m.start(), m.group(1) or m.group(2)) for m in MODULE_RE.finditer(text)]
        for index, (start, module) in enumerate(starts):
            end = starts[index + 1][0] if index + 1 < len(starts) else len(text)
            body = text[start:end]
            paths = defaultdict(list)
            unparsed = False
            for block in re.findall(r"\bspecify\b(.*?)\bendspecify\b", body, re.S):
                # compiler directives take a whole line and no semicolon
                block = re.sub(r"^\s*`[^\n]*", "", block, flags=re.M)
                for statement in block.split(";"):
                    statement = " ".join(statement.split())
                    if not re.search(r"[=*]>", statement):
                        continue
                    if statement.startswith(("ifnone", "$")):
                        continue
                    path = parse_path(statement)
                    if path is None:
                        unparsed = True
                        continue
                    sources, polarity, destinations, cond = path
                    for pair in itertools.product(sources, destinations):
                        # both branches of an ifdef may declare the path
                        if (polarity, cond) not in paths[pair]:
                            paths[pair].append((polarity, cond))
            # A library file often defines a cell several times under
            # ifdefs. Keep the definition that has specify paths.
            if paths or unparsed or module not in models:
                models[module] = dict(paths)
                models.unparsed.discard(module)
                if unparsed:
                    models.unparsed.add(module)
    return models


def closing_paren(text, start):
    """Position of the parenthesis that closes the one at text[start]."""
    depth = 0
    for at in range(start, len(text)):
        depth += (text[at] == "(") - (text[at] == ")")
        if depth == 0:
            return at
    return -1


def parse_path(statement):
    """(sources, polarity, destinations, condition or None) of a path, or None.

    The statement is "[if (condition)] (A, B +=> X) = delays" with an
    optional edge and an optional "(X +: data)" as destination.
    """
    cond = None
    m = re.match(r"if\s*\(", statement)
    if m:
        end = closing_paren(statement, m.end() - 1)
        if end < 0:
            return None
        cond = strip_parens(statement[m.end():end].strip())
        statement = statement[end + 1:].lstrip()
    if not statement.startswith("("):
        return None
    end = closing_paren(statement, 0)
    if end < 0 or not statement[end + 1:].lstrip().startswith("="):
        return None
    m = re.fullmatch(r"(?:(?:posedge|negedge|edge)\s+)?([^=*+-]*?)\s*([+-]?)\s*[=*]>\s*(.*)",
                     statement[1:end].strip())
    if not m:
        return None
    target = m.group(3).strip()
    data = re.fullmatch(r"\(((?:[^:\[]|\[[^\]]*\])*?)\s*[+-]?\s*:.*\)", target)
    if data:
        target = data.group(1)
    names = []
    for group in (m.group(1), strip_parens(target)):
        names.append(["".join(name.split()) for name in group.split(",")])
        if not all(re.fullmatch(r"[\w$]+(\[[\w:]+\])?", name) for name in names[-1]):
            return None
    return names[0], m.group(2), names[1], cond


def strip_parens(text):
    """Drop parentheses that enclose the whole expression."""
    while text.startswith("(") and text.endswith(")"):
        depth = 0
        for index, char in enumerate(text):
            depth += char == "("
            depth -= char == ")"
            if depth == 0 and index < len(text) - 1:
                return text
        text = text[1:-1].strip()
    return text


def read_arcs(name):
    """(instance, source, destination) -> [(role, sense, rise (min, max), fall (min, max))]"""
    arcs = defaultdict(list)
    for line in read_text(name).splitlines():
        fields = line.split()
        if not fields or fields[0].startswith("#"):
            continue
        if len(fields) != 9:
            sys.exit(f"{name}: unexpected line: {line.rstrip()}")
        inst, src, dst, role, sense = fields[:5]
        values = [float(v) for v in fields[5:]]
        arcs[(unescape(inst), src, dst)].append(
            (role, sense, (values[0], values[1]), (values[2], values[3])))
    return arcs


def unescape(name):
    return re.sub(r"\\(.)", r"\1", name)


TRIPLE_RE = re.compile(r"\(\s*([^()]*?)\s*\)")


def parse_triple(text):
    """'0.1::0.2' -> (min, max) as floats; None for an empty value."""
    if not text:
        return None
    parts = text.split(":")
    numbers = [float(p) for p in parts if p.strip()]
    if not numbers:
        return None
    return (numbers[0], numbers[-1])


def match_entries(entries, arcs, scale, tolerance):
    """Pair each SDF entry with one arc by delay value.

    entries: [[(min, max) or None, ...]] with rise and fall first.
    Returns a list of arc indices, or None when no pairing fits or two
    pairings fit equally well and would give different results.
    """
    def distance(values, arc):
        total = 0.0
        for value, wanted in zip(values[:2], arc[2:4]):
            if value is None:
                continue
            for got, exact in zip(value, wanted):
                error = abs(got - exact / scale)
                if error > tolerance:
                    return None
                total += error
        return total

    best = None
    tied = False
    for order in itertools.permutations(range(len(arcs)), len(entries)):
        total = 0.0
        for values, arc_index in zip(entries, order):
            d = distance(values, arcs[arc_index])
            if d is None:
                total = None
                break
            total += d
        if total is None:
            continue
        if best is None or total < best[0] - 1e-12:
            best, tied = (total, order), False
        elif abs(total - best[0]) <= 1e-12:
            # The same fit: harmless only if the senses come out the same.
            if [arcs[i][1] for i in order] != [arcs[i][1] for i in best[1]]:
                tied = True
    if best is None or tied:
        return None
    return list(best[1])


def main():
    parser = argparse.ArgumentParser(
        description="Split repeated IOPATH entries of an OpenSTA SDF file "
                    "into COND entries, using the arc senses from OpenSTA "
                    "and the conditions of the Verilog cell models.")
    parser.add_argument("sdf")
    parser.add_argument("arcs", help="file written by write_arc_senses")
    parser.add_argument("verilog", nargs="+", help="Verilog cell models")
    parser.add_argument("-o", "--output", required=True)
    parser.add_argument("--keep-tristate", action="store_true",
                        help="do not add tristate disable delays")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()

    models = read_models(args.verilog)
    arcs = read_arcs(args.arcs)
    lines = read_text(args.sdf).split("\n")

    scale = 1e-9
    for line in lines[:40]:
        m = re.match(r"\s*\(TIMESCALE\s+([\d.]+)\s*([munpf]?s)\s*\)", line)
        if m:
            unit = {"s": 1.0, "ms": 1e-3, "us": 1e-6, "ns": 1e-9,
                    "ps": 1e-12, "fs": 1e-15}[m.group(2)]
            scale = float(m.group(1)) * unit
    # OpenSTA prints three decimals.
    tolerance = 0.0011

    iopath_re = re.compile(r"^(\s*)\(IOPATH\s+(\S+)\s+(\S+)\s+(.*)\)\s*$")
    out = []
    counts = defaultdict(int)
    problems = defaultdict(list)

    index = 0
    while index < len(lines):
        line = lines[index]
        if not re.match(r"\s*\(CELL\b", line):
            out.append(line)
            index += 1
            continue
        # one CELL entry: up to the next CELL or the end of the file
        end = index + 1
        while end < len(lines) and not re.match(r"\s*\(CELL\b", lines[end]):
            end += 1
        cell = lines[index:end]
        index = end
        text = "\n".join(cell)
        m = re.search(r'\(CELLTYPE\s+"([^"]+)"\s*\)', text)
        celltype = m.group(1) if m else None
        # parentheses that belong to the name are escaped
        m = re.search(r"\(INSTANCE\s*((?:\\.|[^)\\])*)\)", text)
        instance = unescape(m.group(1).strip()) if m else ""
        model = models.get(celltype, {})

        groups = defaultdict(list)       # (src, dst) -> [line number in cell]
        for number, cline in enumerate(cell):
            m = iopath_re.match(cline)
            # An IOPATH on the second line of a "(COND <condition>" entry
            # closes that entry too. It has its condition; leave it alone.
            if m and cline.count("(") == cline.count(")"):
                groups[(m.group(2), m.group(3))].append(number)

        replace = {}                     # line number -> list of new lines
        for (src, dst), numbers in groups.items():
            known = arcs.get((instance, src, dst), [])
            where = f"{instance} ({celltype}) {src} -> {dst}"
            tristate = [a for a in known if a[0].startswith("tristate")]
            if tristate:
                if args.keep_tristate or len(numbers) != 1:
                    continue
                new = tristate_entry(cell[numbers[0]], iopath_re, tristate,
                                     scale, tolerance)
                if new is None:
                    problems["tristate entry not understood"].append(where)
                else:
                    replace[numbers[0]] = [new]
                    counts["tristate enable pins completed"] += 1
                continue
            if len(numbers) < 2:
                continue
            counts["repeated pin pairs"] += 1
            if len(known) < len(numbers):
                problems["no arc senses for the instance"].append(where)
                continue
            if celltype in models.unparsed:
                problems["Verilog path not understood"].append(where)
                continue
            declared = model.get((src, dst))
            if not declared:
                problems["no specify paths in the Verilog model"].append(where)
                continue
            if any(cond is None or pol == "" for pol, cond in declared):
                problems["Verilog paths without condition or polarity"].append(where)
                continue
            entries = []
            for number in numbers:
                values = TRIPLE_RE.findall(iopath_re.match(cell[number]).group(4))
                entries.append([parse_triple(v) for v in values])
            order = match_entries(entries, known, scale, tolerance)
            if order is None:
                problems["delay values do not identify the arcs"].append(where)
                continue
            senses = [POLARITY.get(known[i][1]) for i in order]
            if None in senses or len(set(senses)) != len(senses):
                problems["arc senses are not one positive and one negative"].append(where)
                continue
            if not {pol for pol, _ in declared} <= set(senses):
                problems["a Verilog path has no arc of its polarity"].append(where)
                continue
            for number, sense in zip(numbers, senses):
                m = iopath_re.match(cell[number])
                indent, values = m.group(1), m.group(4)
                replace[number] = [
                    f"{indent}(COND {cond} (IOPATH {src} {dst} {values}))"
                    for pol, cond in declared if pol == sense]
            counts["repeated pin pairs split"] += 1
            if args.verbose:
                print(f"split {where}: {' '.join(senses)}")

        for number, cline in enumerate(cell):
            out.extend(replace.get(number, [cline]))

    with open(args.output, "w", encoding="latin-1", newline="") as fd:
        fd.write("\n".join(out))

    for key in ("repeated pin pairs", "repeated pin pairs split",
                "tristate enable pins completed"):
        print(f"{counts[key]:6d} {key}")
    for reason, places in problems.items():
        print(f"{len(places):6d} left unchanged: {reason}")
        for place in places[:5 if not args.verbose else None]:
            print(f"         {place}")
    return 1 if problems else 0


def tristate_entry(line, iopath_re, tristate, scale, tolerance):
    """(IOPATH TE Z (z1) (z0)) -> (IOPATH TE Z (z1) (z0) (0z) (z1) (1z) (z0))

    or, from later versions of OpenSTA, () () (0z) (z1) (1z) (z0) -> the same.
    """
    m = iopath_re.match(line)
    values = TRIPLE_RE.findall(m.group(4))
    if len(values) == 6 and not values[0] and not values[1]:
        values[0], values[1] = values[3], values[5]
        return (f"{m.group(1)}(IOPATH {m.group(2)} {m.group(3)} "
                + " ".join(f"({v})" for v in values) + ")")
    disable = [a for a in tristate if a[0] == "tristate_disable"]
    enable = [a for a in tristate if a[0] == "tristate_enable"]
    if len(values) != 2 or len(disable) != 1 or len(enable) != 1:
        return None
    entry = [parse_triple(v) for v in values]
    if match_entries([entry], enable, scale, tolerance) is None:
        return None

    def triple(pair):
        low, high = (v / scale for v in pair)
        return f"({low:.3f}::{high:.3f})"

    z1, z0 = (f"({v})" for v in values)
    to_z_from_0 = triple(disable[0][2])
    to_z_from_1 = triple(disable[0][3])
    return (f"{m.group(1)}(IOPATH {m.group(2)} {m.group(3)} "
            f"{z1} {z0} {to_z_from_0} {z1} {to_z_from_1} {z0})")


if __name__ == "__main__":
    sys.exit(main())
