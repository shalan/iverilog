#!/usr/bin/env python3
"""Give the timing arcs of a liberty file the conditions an SDF file needs.

A cell such as an XOR has a positive-unate and a negative-unate timing arc
between the same two pins. Where the liberty file has no "when" and no
"sdf_cond" on them, a timing analyzer writes both to SDF as plain
"(IOPATH A X ...)" entries, and a simulator, which applies the entries in
order, gives every state of the cell the delays of the second one.

The cell's Verilog model does tell the states apart: each conditional path
has a polarity, "if (!B) (A +=> X)" and "if (B) (A -=> X)". This script
reads the liberty file and the Verilog cell models and, for every pair of
pins that has one positive-unate and one negative-unate combinational arc
without a condition, replaces each arc by one copy per Verilog path of the
same polarity, with

    when : "<condition>";
    sdf_cond : "<condition>";

The delay tables are copied unchanged, so static timing results stay the
same, and the timing analyzer now writes "(COND <condition> (IOPATH ...))"
entries that match the paths of the Verilog model.

    lib_add_sdf_cond.py -v cells.v [-v more.v] -o OUTDIR file.lib [more.lib ...]

Each liberty file is written under its own name into OUTDIR; the input
files are never changed. Pin pairs the script cannot resolve are left as
they were and reported, and the exit status is then 1.

A group's opening brace is expected on the line of the group's name, as
liberty files are normally written.

Distributed under the terms of the GNU General Public License, version 2
or later, like the rest of this source tree (see COPYING).
"""

import argparse
import os
import re
import sys
from collections import defaultdict

from sdf_split_arcs import read_models

SENSE = {"positive_unate": "+", "negative_unate": "-"}

# strings (tables continue over lines with a backslash), comments, braces
TOKEN_RE = re.compile(r'"(?:[^"\\]|\\.)*"|/\*.*?\*/|[{}]', re.S)
HEADER_RE = re.compile(r'\s*([\w$]+)\s*\(\s*"?([^")]*?)"?\s*\)\s*$')


def attribute(text, name):
    m = re.search(r'^\s*%s\s*:\s*"?([^";]*?)"?\s*;' % name, text, re.M)
    return m.group(1).strip() if m else None


def find_timing_groups(text):
    """[(cell, pin, start, end, attributes)] for every timing group of a pin.

    start is the beginning of the group's first line and end the position
    after its closing brace.
    """
    found = []
    stack = []          # [kind, name, line start, [spans of nested groups]]
    for m in TOKEN_RE.finditer(text):
        token = m.group(0)
        if token == "{":
            line_start = text.rfind("\n", 0, m.start()) + 1
            header = HEADER_RE.match(text, line_start, m.start())
            kind, name = (header.group(1), header.group(2)) if header else ("", "")
            stack.append([kind, name, line_start, []])
        elif token == "}":
            if not stack:
                sys.exit("unbalanced braces in the liberty file")
            kind, name, start, nested = stack.pop()
            end = m.end()
            if stack:
                stack[-1][3].append((start, end))
            if (kind == "timing" and len(stack) >= 2 and stack[-1][0] == "pin"
                    and stack[-2][0] == "cell"):
                # the group's own attributes: its text without nested groups
                own, at = [], start
                for a, b in nested:
                    own.append(text[at:a])
                    at = b
                own.append(text[at:end])
                own = "".join(own)
                attrs = {key: attribute(own, key) for key in
                         ("related_pin", "timing_sense", "timing_type", "when")}
                found.append((stack[-2][1], stack[-1][1], start, end, attrs))
    if stack:
        sys.exit("unbalanced braces in the liberty file")
    return found


def liberty_condition(cond):
    """A Verilog path condition as a liberty boolean expression, or None."""
    text = re.sub(r"([\w$]+)\s*===?\s*1'b1", r"\1", cond)
    text = re.sub(r"([\w$]+)\s*===?\s*1'b0", r"!\1", text)
    text = text.replace("&&", "&").replace("||", "|").replace("~", "!")
    if not re.fullmatch(r"[\w$!&|() ]+", text):
        return None
    return text


def add_conditions(text, models, counts, problems):
    groups = defaultdict(list)       # (cell, pin, related pin) -> [group]
    for cell, pin, start, end, attrs in find_timing_groups(text):
        related = attrs["related_pin"]
        if related is None or " " in related or attrs["when"] is not None:
            continue
        if attrs["timing_type"] not in (None, "combinational"):
            continue
        groups[(cell, pin, related)].append((start, end, attrs["timing_sense"]))

    edits = []                       # (start, end, new text)
    cells = set()
    for (cell, pin, related), arcs in groups.items():
        if len(arcs) < 2:
            continue
        counts["pin pairs with more than one unconditional arc"] += 1
        where = f"{cell} {related} -> {pin}"
        senses = [SENSE.get(sense) for _, _, sense in arcs]
        if len(arcs) != 2 or sorted(senses, key=str) != ["+", "-"]:
            problems["arcs are not one positive and one negative"].append(where)
            continue
        declared = models.get(cell, {}).get((related, pin))
        if not declared:
            problems["no specify paths in the Verilog model"].append(where)
            continue
        if any(cond is None or pol == "" for pol, cond in declared):
            problems["Verilog paths without condition or polarity"].append(where)
            continue
        conditions = {pol: [(cond, liberty_condition(cond))
                            for p, cond in declared if p == pol] for pol in "+-"}
        if not conditions["+"] or not conditions["-"]:
            problems["no Verilog path for one of the polarities"].append(where)
            continue
        if any(when is None for pol in "+-" for _, when in conditions[pol]):
            problems["Verilog condition is not a plain boolean expression"].append(where)
            continue
        for (start, end, _), sense in zip(arcs, senses):
            group = text[start:end]
            brace = group.index("{") + 1
            # indentation of the group's first attribute
            m = re.match(r"[ \t]*\n([ \t]*)", group[brace:])
            indent = m.group(1) if m else " "
            copies = []
            for sdf_cond, when in conditions[sense]:
                copies.append(f'{group[:brace]}\n{indent}when : "{when}";'
                              f'\n{indent}sdf_cond : "{sdf_cond}";{group[brace:]}')
            edits.append((start, end, "\n".join(copies)))
            counts["timing groups written for them"] += len(copies)
        counts["pin pairs given conditions"] += 1
        cells.add(cell)
    counts["cells changed"] += len(cells)

    out, at = [], 0
    for start, end, new in sorted(edits):
        out.append(text[at:start])
        out.append(new)
        at = end
    out.append(text[at:])
    return "".join(out)


def main():
    parser = argparse.ArgumentParser(
        description="Add when and sdf_cond to the liberty timing arcs that "
                    "differ only in their sense, using the conditions of the "
                    "Verilog cell models.")
    parser.add_argument("liberty", nargs="+", help="liberty files")
    parser.add_argument("-v", "--verilog", action="append", required=True,
                        help="Verilog cell models (can be repeated)")
    parser.add_argument("-o", "--output", required=True,
                        help="folder for the new liberty files")
    args = parser.parse_args()

    models = read_models(args.verilog)
    os.makedirs(args.output, exist_ok=True)
    failed = False
    for name in args.liberty:
        target = os.path.join(args.output, os.path.basename(name))
        if os.path.exists(target) and os.path.samefile(name, target):
            sys.exit(f"{name}: the output folder is the folder of the input file")
        with open(name, encoding="utf-8", errors="replace") as fd:
            text = fd.read()
        counts = defaultdict(int)
        problems = defaultdict(list)
        text = add_conditions(text, models, counts, problems)
        with open(target, "w", encoding="utf-8") as fd:
            fd.write("/* when and sdf_cond added to arcs that differ only in "
                     "their sense, by lib_add_sdf_cond.py */\n")
            fd.write(text)
        print(f"{name} -> {target}")
        for key in ("pin pairs with more than one unconditional arc",
                    "pin pairs given conditions",
                    "timing groups written for them", "cells changed"):
            print(f"{counts[key]:6d} {key}")
        for reason, places in problems.items():
            print(f"{len(places):6d} left unchanged: {reason}")
            for place in places:
                print(f"         {place}")
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
