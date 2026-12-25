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
files are never changed.

Options for a result in the style of the other SkyWater sky130 libraries
(sky130_fd_sc_hs and others, which have these conditions already):

    --parens      write each condition in one pair of parentheses, "(!B)"
    --sorted      put the two attributes in alphabetical order among the
                  statements of the timing group, instead of at its top
    --no-comment  do not add the comment line at the top of the file

Pin pairs the script cannot resolve are left as they were and reported,
and the exit status is then 1. Arcs that have a "when" or an "sdf_cond"
already are not touched.

Distributed under the terms of the GNU General Public License, version 2
or later, like the rest of this source tree (see COPYING).
"""

import argparse
import os
import re
import sys
from collections import defaultdict

from sdf_split_arcs import read_models, read_text

SENSE = {"positive_unate": "+", "negative_unate": "-"}

# strings (tables continue over lines with a backslash), comments, braces
TOKEN_RE = re.compile(r'"(?:[^"\\]|\\.)*"|/\*.*?\*/|[{}]', re.S)
HEADER_RE = re.compile(r'([\w$]+)\s*\(\s*"?([^()"]*?)"?\s*\)\s*$')
STATEMENT_RE = re.compile(r'^[ \t]*([\w$]+)[ \t]*:', re.M)
# strings and comments come first, so that nothing inside them is a match
ATTRIBUTE_RE = re.compile(
    r'"(?:[^"\\]|\\.)*"|/\*.*?\*/|([\w$]+)\s*:\s*("(?:[^"\\]|\\.)*"|[^;\n}]*)', re.S)
PINS = ("pin", "bus", "bundle")


def attributes(text):
    """name -> value of the attributes of a group without nested groups."""
    return {m.group(1): m.group(2).strip().strip('"').strip()
            for m in ATTRIBUTE_RE.finditer(text) if m.group(1)}


def find_timing_groups(text):
    """[(cell, pin, start, end, attributes, statements)] for every timing
    group of a pin.

    start is the beginning of the group's first line and end the position
    after its closing brace. statements lists the group's own attributes
    and nested groups in file order, as (name, start of its line).
    """
    found = []
    stack = []          # [kind, name, start, [spans of nested groups]]
    after = 0           # position after the last brace or comment
    for m in TOKEN_RE.finditer(text):
        token = m.group(0)
        if token == "{":
            header = HEADER_RE.search(text, after, m.start())
            if header:
                kind, name, start = header.group(1), header.group(2), header.start()
                line_start = text.rfind("\n", 0, start) + 1
                if not text[line_start:start].strip():
                    start = line_start
            else:
                kind, name, start = "", "", m.start()
            stack.append([kind, name, start, []])
            after = m.end()
        elif token == "}":
            if not stack:
                sys.exit("unbalanced braces in the liberty file")
            kind, name, start, nested = stack.pop()
            end = after = m.end()
            if stack:
                stack[-1][3].append((start, end, kind))
            cell = next((g[1] for g in reversed(stack) if g[0] == "cell"), None)
            if kind == "timing" and cell is not None and stack[-1][0] in PINS:
                # the group's own attributes: its text without nested groups
                own, at = [], start
                statements = []
                for a, b, name in nested + [(end, end, None)]:
                    piece = text[at:a]
                    own.append(piece)
                    statements += [(m.group(1), at + m.start())
                                   for m in STATEMENT_RE.finditer(piece)]
                    if name is not None:
                        statements.append((name, a))
                    at = b
                found.append((cell, stack[-1][1], start, end,
                              attributes("\n".join(own)), statements))
        elif token[0] == "/":
            after = m.end()
    if stack:
        sys.exit("unbalanced braces in the liberty file")
    return found


def liberty_condition(cond):
    """A Verilog path condition as a liberty boolean expression, or None."""
    # A == 1'b1 and A !== 0 are A; A === 1'b0 and A != 1 are !A
    text = re.sub(r"([\w$]+)\s*([=!])==?\s*(?:1'[bB])?([01])\b(?!')",
                  lambda m: ("" if (m.group(2) == "=") == (m.group(3) == "1")
                             else "!") + m.group(1), cond)
    text = text.replace("&&", "&").replace("||", "|").replace("~", "!")
    if not re.fullmatch(r"[\w$!&|() ]+", text):
        return None
    return text


def in_parentheses(cond):
    """The condition without blanks, in exactly one pair of parentheses."""
    text = cond.replace(" ", "")
    while text.startswith("(") and text.endswith(")"):
        depth = 0
        for at, char in enumerate(text):
            depth += (char == "(") - (char == ")")
            if depth == 0:
                break
        if at != len(text) - 1:
            break               # "(A)&(B)": the first pair closes early
        text = text[1:-1]
    return f"({text})"


def with_attributes(text, start, end, statements, new, in_order):
    """The timing group text[start:end] with the attributes new added.

    new is [(name, value)]. They go after the opening brace, or with
    in_order before the first statement of the group whose name sorts
    after theirs (at the end of the group if there is none).
    """
    group = text[start:end]
    if not in_order:
        brace = group.index("{") + 1
        # indentation of the group's first attribute
        m = re.match(r"[ \t]*(\r?\n)([ \t]*)", group[brace:])
        newline, indent = m.groups() if m else ("\n", " ")
        lines = "".join(f'{newline}{indent}{name} : "{value}";' for name, value in new)
        return group[:brace] + lines + group[brace:]
    # only the group's own statements; skip its own header line
    statements = [(name, at - start) for name, at in statements if at > start]
    last_line = group.rfind("\n") + 1          # the line of the closing brace
    if statements:
        first = statements[0][1]
        indent = re.match(r"[ \t]*", group[first:]).group(0)
    else:
        indent = re.match(r"[ \t]*", group).group(0) + "    "
    inserts = defaultdict(str)
    for name, value in new:
        where = next((at for other, at in statements if other > name), last_line)
        inserts[where] += f'{indent}{name} : "{value}";\n'
    out, at = [], 0
    for where in sorted(inserts):
        out.append(group[at:where])
        out.append(inserts[where])
        at = where
    out.append(group[at:])
    return "".join(out)


def add_conditions(text, models, counts, problems, parens=False, in_order=False):
    groups = defaultdict(list)       # (cell, pin, related pin) -> [group]
    lists = set()                    # start of the groups with several pins
    only_when = defaultdict(int)     # (cell, pin, related pin) -> groups
    for cell, pin, start, end, attrs, statements in find_timing_groups(text):
        counts["timing groups"] += 1
        if "sdf_cond" in attrs:
            continue
        if attrs.get("timing_type", "combinational") != "combinational":
            continue
        if "when" in attrs:
            # the timing analyzer does not write these to SDF as COND
            only_when[(cell, pin, attrs.get("related_pin"))] += 1
            continue
        related = attrs.get("related_pin", attrs.get("related_bus_pins"))
        if not related:
            problems["timing group without a related pin"].append(f"{cell} {pin}")
            continue
        if len(related.split()) > 1:
            lists.add(start)
        for source in related.split():
            groups[(cell, pin, source)].append((start, end, attrs.get("timing_sense"),
                                                statements))

    for (cell, pin, related), count in only_when.items():
        if count + len(groups.get((cell, pin, related), ())) > 1:
            problems["arcs with a when but no sdf_cond"].append(
                f"{cell} {related} -> {pin}")

    edits = []                       # (start, end, new text)
    cells = set()
    for (cell, pin, related), arcs in groups.items():
        if len(arcs) < 2:
            continue
        counts["pin pairs with more than one unconditional arc"] += 1
        where = f"{cell} {related} -> {pin}"
        senses = [SENSE.get(arc[2]) for arc in arcs]
        if len(arcs) != 2 or sorted(senses, key=str) != ["+", "-"]:
            problems["arcs are not one positive and one negative"].append(where)
            continue
        if any(arc[0] in lists for arc in arcs):
            problems["an arc has several related pins"].append(where)
            continue
        if cell in models.unparsed:
            problems["Verilog path not understood"].append(where)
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
        for (start, end, _, statements), sense in zip(arcs, senses):
            copies = []
            for sdf_cond, when in conditions[sense]:
                if parens:
                    sdf_cond, when = in_parentheses(sdf_cond), in_parentheses(when)
                copies.append(with_attributes(
                    text, start, end, statements,
                    [("when", when), ("sdf_cond", sdf_cond)], in_order))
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
    parser.add_argument("--parens", action="store_true",
                        help='write each condition in one pair of parentheses, '
                             '"(!B)", as the other sky130 libraries do')
    parser.add_argument("--sorted", action="store_true",
                        help="put the attributes in alphabetical order among "
                             "the statements of the timing group")
    parser.add_argument("--no-comment", action="store_true",
                        help="do not add a comment line at the top of the file")
    args = parser.parse_args()

    models = read_models(args.verilog)
    os.makedirs(args.output, exist_ok=True)
    failed = False
    for name in args.liberty:
        target = os.path.join(args.output, os.path.basename(name))
        if os.path.exists(target) and os.path.samefile(name, target):
            sys.exit(f"{name}: the output folder is the folder of the input file")
        text = read_text(name)
        counts = defaultdict(int)
        problems = defaultdict(list)
        text = add_conditions(text, models, counts, problems,
                              args.parens, args.sorted)
        if not counts["timing groups"]:
            problems["no timing groups found"].append(name)
        with open(target, "w", encoding="latin-1", newline="") as fd:
            if not args.no_comment:
                fd.write("/* when and sdf_cond added to arcs that differ only "
                         "in their sense, by lib_add_sdf_cond.py */\n")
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
