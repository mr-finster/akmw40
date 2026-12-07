#!/usr/bin/env python3

import os
import re
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
LANG = os.path.join(HERE, "..", "..", "src", "host", "lang")
MAX_W, MAX_LINES, MAX_TALL_LINES = 27, 10, 9
IDS = ["SHOP_WELCOME", "SHOP_SHORT", "SHOP_THANKS", "STONE_HEAD", "SCISSORS_HEAD", "PAPER_HEAD", "JANKEN_RULES",
       "ROUND_LOST", "ROUND_WON", "ROUND_TIE", "BOSS_FIGHT", "JANKEN_GREAT", "SAINT_NURARI", "VILLAGE_ELDER", "EGLE",
       "KING_HIGH_STONE", "KING_NO_LETTER", "PRINCESS_LORA", "BATTLE_LOST", "SOLD_OUT", "RUN_PRINCESS"]
NO_END = set("「『（〈《【(\"'“‘")
NO_START = set("、。，．・：；！？」』）〉》】ー…々ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ,.:;!?)]'\"”’")


def wide(c):
    return unicodedata.east_asian_width(c) in ("W", "F")


def cells(s):
    n = 0
    for c in s:
        n += 3 if c == "…" else 2 if wide(c) else 1
    return n


def caps(s, code):
    if code == "tr":
        s = s.replace("i", "İ").replace("ı", "I")
    return s.upper()


def wrap(text, code):
    out = []
    for para in caps(text, code).split("\n"):
        toks, cur = [], ""
        for c in para:
            if c == " ":
                cur += c
                toks.append(cur)
                cur = ""
            elif wide(c):
                if cur and not (cur[-1] in NO_END) and c not in NO_START:
                    toks.append(cur)
                    cur = ""
                cur += c
            else:
                if cur and wide(cur[-1]) and cur[-1] not in NO_END and c not in NO_START:
                    toks.append(cur)
                    cur = ""
                cur += c
        if cur:
            toks.append(cur)
        line = ""
        for t in toks:
            if line and cells((line + t).rstrip()) > MAX_W:
                out.append(line.rstrip())
                line = ""
            line += t
        out.append(line.rstrip())
    return out


def load(code):
    path = os.path.join(LANG, code + ".inc")
    got = {}
    for m in re.finditer(r'T\(GAME_MSG_(\w+),\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', open(path, encoding="utf-8").read()):
        s = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2)))
        s = s.replace('\\n', "\n").replace('\\"', '"').replace("\\\\", "\\")
        got[m.group(1)] = s
    return got


def check(code):
    got, bad = load(code), 0
    for i in IDS:
        if i not in got:
            print("%s: GAME_MSG_%s missing" % (code, i))
            bad += 1
            continue
        if not got[i]:
            continue
        lines = wrap(got[i], code)
        w = max(cells(l) for l in lines)
        problems = []
        most = MAX_TALL_LINES if any(wide(c) for c in got[i]) else MAX_LINES
        if len(lines) > most:
            problems.append("%d lines (at most %d)" % (len(lines), most))
        for l in lines:
            if cells(l) > MAX_W:
                problems.append("a line of %d cells (at most %d): %s" % (cells(l), MAX_W, l))
            if l != l.strip():
                problems.append("space at a line's end")
        if problems or "-v" in sys.argv:
            print("%s GAME_MSG_%s: %d lines, %d wide%s" % (code, i, len(lines), w, "" if not problems else "  <-- " + "; ".join(problems)))
            for l in lines:
                print("    |" + l + "|")
        bad += bool(problems)
    print("%s: %d messages, %d problems" % (code, len(IDS), bad))
    return bad


if __name__ == "__main__":
    codes = [a for a in sys.argv[1:] if not a.startswith("-")] or ["ko", "ja", "zh-Hans", "zh-Hant", "es", "pt-BR", "fr", "ru", "de", "it", "pl", "tr"]
    sys.exit(1 if sum(check(c) for c in codes) else 0)
