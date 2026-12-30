#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Checks and extracts the command blocks of the README's "Headset quick start".
#   readme_blocks.py check README.md
#       Every fenced block of that part is a sh block whose first line says where it runs, "# on the PC",
#       "# outer adb shell" or "# guest launcher script", and every command in it that runs on the headset names its
#       program by full path and is one that side has. A line of an "# outer adb shell" block also stays the same
#       command when the PC runs it as adb shell '<line>', which the README allows: it holds no single quote.
#       Prints one line and ends with status 1 when a line breaks that.
#   readme_blocks.py block README.md HEADING KIND [INDEX]
#       Prints the lines (without the first) of the INDEXth block (default 0) of that kind under the heading whose
#       text is HEADING, for the checks that run a block as the README has it.
import re
import shlex
import sys

KINDS = ("# on the PC", "# outer adb shell", "# guest launcher script")
TOYBOX = {"id", "mkdir", "touch", "rm", "chmod", "mv", "ls", "cat", "grep", "setenforce"}   # all in Android 14's toybox
TOOLBOX = {"setprop", "getprop"}
GUEST = {"/system/bin/cmd", "/system/bin/logcat", "/data/local/tmp/yieldtest-arm64"}
BUILTIN = {"echo", "exit"}


def blocks(path):
    """(heading, language, [lines]) of every fenced block from "## Headset quick start" to the end."""
    out, heading, inside, lang, lines, started = [], "", False, "", [], False
    for line in open(path, encoding="utf-8").read().split("\n"):
        if not inside and line.startswith("## "):
            started = line == "## Headset quick start"
        if not started:
            continue
        if not inside and re.match(r"#{2,4} ", line):
            heading = line.lstrip("#").strip()
        elif line.startswith("```"):
            if inside:
                out.append((heading, lang, lines))
            else:
                lang, lines = line[3:].strip(), []
            inside = not inside
        elif inside:
            lines.append(line)
    return out


def commands(line):
    """The simple commands of a shell line: split at && || ; outside quotes, leading VAR=value words dropped."""
    parts, cur, quote = [], "", ""
    i = 0
    while i < len(line):
        c = line[i]
        if quote:
            quote = "" if c == quote else quote
            cur += c
        elif c in "'\"":
            quote = c
            cur += c
        elif line.startswith("&&", i) or line.startswith("||", i):
            parts.append(cur)
            cur = ""
            i += 1
        elif c == ";":
            parts.append(cur)
            cur = ""
        else:
            cur += c
        i += 1
    parts.append(cur)
    out = []
    for part in parts:
        words = part.split()
        while words and re.match(r"[A-Za-z_][A-Za-z0-9_]*=", words[0]):
            words = words[1:]
        if words:
            out.append(words)
    return out


def headset(words, side):
    """None when this command may run on that side of the headset, else what is wrong with it."""
    prog = words[0]
    if prog in BUILTIN:
        return None
    if side == "guest":
        return None if prog in GUEST else "the guest launcher script may not run " + prog
    if prog == "/system/bin/toybox":
        return None if len(words) > 1 and words[1] in TOYBOX else "not a toybox tool this file names: " + " ".join(words[:2])
    if prog == "/system/bin/toolbox":
        return None if len(words) > 1 and words[1] in TOOLBOX else "not a toolbox tool: " + " ".join(words[:2])
    if side == "pc-adb" and prog in ("/system/bin/cmd", "/system/bin/logcat"):
        return None   # a plain Android device has one side
    return "not a full path to a program of that side: " + prog


def through_adb(line):
    """What the headset's shell is handed when a PC shell runs  adb shell '<line>' : adb joins its arguments with
    blanks. None when the PC's shell cannot read that command at all."""
    try:
        words = shlex.split("adb shell '%s'" % line)
    except ValueError:
        return None
    return " ".join(words[2:])


def check(path):
    bad, count = [], {k: 0 for k in KINDS}
    for heading, lang, lines in blocks(path):
        where = "%s: %s" % (heading, lines[0] if lines else "(empty)")
        if lang != "sh" or not lines or lines[0] not in KINDS:
            bad.append("block without a first line that says where it runs, under " + where)
            continue
        count[lines[0]] += 1
        for line in lines[1:]:
            if not line.strip() or line.startswith("#"):
                continue
            if lines[0] == KINDS[0]:
                # the PC may run anything of its own; what it hands to "adb shell" runs on the headset
                for m in re.finditer(r"\badb shell (.*)", line):
                    rest = m.group(1).split(" | ")[0].strip()
                    quoted = rest[:1] in "'\""
                    if quoted:
                        rest = rest[1:rest.rindex(rest[0])] if rest.count(rest[0]) > 1 else rest[1:]
                    # a quoted argument is a whole command line for the headset's shell; without quotes the PC's
                    # shell ends the command at the first && || or ;
                    for words in commands(rest) if quoted else commands(rest)[:1]:
                        why = headset(words, "pc-adb")
                        if why:
                            bad.append("%s: %s" % (where, why))
            else:
                side = "guest" if lines[0] == KINDS[2] else "outer"
                if side == "outer" and through_adb(line) != line:
                    bad.append("%s: this line is another command when it is run as adb shell '<line>': %s" % (where, line))
                for words in commands(line.split(" > ")[0] if side == "guest" else line):
                    if words[0] == ">":
                        continue
                    why = headset(words, side)
                    if why:
                        bad.append("%s: %s" % (where, why))
    total = sum(count.values())
    print("%d blocks: %d on the PC, %d outer adb shell, %d guest launcher script; %d lines break the rules%s"
          % (total, count[KINDS[0]], count[KINDS[1]], count[KINDS[2]], len(bad), "".join(" [%s]" % b for b in bad[:5])))
    return 1 if bad or not total else 0


def block(path, heading, kind, index):
    found = [lines[1:] for h, lang, lines in blocks(path) if h == heading and lines and lines[0] == kind]
    if index >= len(found):
        sys.stderr.write("no such block under '%s'\n" % heading)
        return 1
    print("\n".join(found[index]))
    return 0


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "check":
        sys.exit(check(sys.argv[2]))
    if len(sys.argv) in (5, 6) and sys.argv[1] == "block":
        sys.exit(block(sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]) if len(sys.argv) == 6 else 0))
    sys.stderr.write(__doc__ or "usage: readme_blocks.py check|block ...\n")
    sys.exit(2)
