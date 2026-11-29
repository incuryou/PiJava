#!/usr/bin/env python3
"""Generate src/pinyin_data.h from Unicode Unihan kMandarin readings.

Coverage: CJK Unified Ideographs basic block U+4E00–U+9FFF.
Source: Unicode Character Database, Unihan_Readings.txt, field kMandarin.
The first kMandarin reading is the preferred (most common) PRC pronunciation,
per UAX #38. Tone marks / tone digits are stripped; ü is written as v so the
table stays ASCII. Characters with no kMandarin entry are omitted (lookups
return null) and the sorter places them after the letters a–z, by code point.

Usage:
    python3 tools/gen_pinyin_table.py --readings PATH/Unihan_Readings.txt \\
        --output src/pinyin_data.h

The readings file is not shipped in the source tree. Obtain Unihan.zip from
https://www.unicode.org/Public/UCD/latest/ucd/Unihan.zip (or a versioned
URL such as https://www.unicode.org/Public/18.0.0/ucd/Unihan.zip) and extract
Unihan_Readings.txt. This script is a host-side generator; the emulator
uses only the generated C++ table and does not depend on a system locale.

License of the generated data: Unicode License, © Unicode, Inc.
See https://www.unicode.org/terms_of_use.html
This generator script is provided with the project source and may be
redistributed with the same project terms; it contains no Unihan data itself.
"""
from __future__ import annotations

import argparse
import datetime
import re
import sys
from pathlib import Path

FIRST, LAST = 0x4E00, 0x9FFF

TONE = {
    "ā": "a", "á": "a", "ǎ": "a", "à": "a", "Ā": "a", "Á": "a", "Ǎ": "a", "À": "a",
    "ē": "e", "é": "e", "ě": "e", "è": "e", "Ē": "e", "É": "e", "Ě": "e", "È": "e",
    "ê": "e", "ế": "e", "ề": "e", "ê̄": "e", "ê̌": "e", "Ê": "e",
    "ī": "i", "í": "i", "ǐ": "i", "ì": "i", "Ī": "i", "Í": "i", "Ǐ": "i", "Ì": "i",
    "ō": "o", "ó": "o", "ǒ": "o", "ò": "o", "Ō": "o", "Ó": "o", "Ǒ": "o", "Ò": "o",
    "ū": "u", "ú": "u", "ǔ": "u", "ù": "u", "Ū": "u", "Ú": "u", "Ǔ": "u", "Ù": "u",
    "ǖ": "v", "ǘ": "v", "ǚ": "v", "ǜ": "v", "ü": "v", "Ü": "v",
    "Ǖ": "v", "Ǘ": "v", "Ǚ": "v", "Ǜ": "v",
    "ń": "n", "ň": "n", "ǹ": "n", "ńg": "ng", "ňg": "ng", "ǹg": "ng",
    "m̄": "m", "ḿ": "m", "m̀": "m",
}


def strip_tone(reading: str) -> str:
    out = []
    i = 0
    s = reading.strip()
    # Combining marks after a vowel: U+0304, 0301, 030C, 0300
    combining = set("\u0304\u0301\u030c\u0300")
    while i < len(s):
        ch = s[i]
        # two-char keys first (ê̄ etc. may already be composed in TONE)
        if i + 1 < len(s) and ch + s[i + 1] in TONE:
            out.append(TONE[ch + s[i + 1]])
            i += 2
            continue
        if ch in TONE:
            out.append(TONE[ch])
        elif ch in combining:
            pass
        else:
            out.append(ch)
        i += 1
    text = "".join(out).lower()
    # numeric-tone form: "zhong4", "lv3", "n2"
    text = re.sub(r"[1-5]$", "", text)
    text = re.sub(r"[^a-z]", "", text)
    return text


def parse_readings(path: Path):
    mapping = {}
    unicode_version = ""
    date = ""
    with path.open(encoding="utf-8") as f:
        for line in f:
            if line.startswith("# Unicode Version"):
                unicode_version = line[1:].strip()
            elif line.startswith("# Date:"):
                date = line[1:].strip()
            if not line.startswith("U+"):
                continue
            parts = line.rstrip("\n").split("\t")
            if len(parts) < 3 or parts[1] != "kMandarin":
                continue
            cp = int(parts[0][2:], 16)
            if cp < FIRST or cp > LAST:
                continue
            first = parts[2].split()[0]
            syl = strip_tone(first)
            if syl and syl[0] in "abcdefghijklmnopqrstuvwxyz":
                mapping[cp] = syl
    return mapping, unicode_version, date


def emit(mapping, unicode_version, date, readings_name, out: Path):
    syllables = sorted(set(mapping.values()), key=lambda s: (s, s))
    # index 0 = unmapped
    index_of = {s: i + 1 for i, s in enumerate(syllables)}
    count = LAST - FIRST + 1
    table = [0] * count
    for cp, syl in mapping.items():
        table[cp - FIRST] = index_of[syl]
    covered = sum(1 for v in table if v)
    lines = []
    a = lines.append
    a("/*")
    a(" * Generated file — do not edit by hand.")
    a(f" * Generator: tools/gen_pinyin_table.py")
    a(f" * Source: Unicode Unihan_Readings.txt ({readings_name}), field kMandarin.")
    if unicode_version:
        a(f" * {unicode_version}.")
    if date:
        a(f" * {date}.")
    a(f" * Coverage: U+4E00–U+9FFF, {covered} of {count} code points have a reading.")
    a(" * The first kMandarin value is the preferred PRC pronunciation (UAX #38).")
    a(" * Syllables are lowercase ASCII without tones; ü is recorded as v.")
    a(" *")
    a(" * Unicode Data Files © Unicode, Inc.")
    a(" * Unicode and the Unicode Logo are registered trademarks of Unicode, Inc.")
    a(" * For terms of use and license, see https://www.unicode.org/terms_of_use.html")
    a(" */")
    a("#pragma once")
    a("#include <cstdint>")
    a("namespace pinyin_data {")
    a("constexpr uint32_t kFirst = 0x4E00;")
    a("constexpr uint32_t kLast  = 0x9FFF;")
    a(f"constexpr int kCovered = {covered};")
    a("inline constexpr const char* kSyllables[] = {")
    a('    "",')
    for s in syllables:
        a(f'    "{s}",')
    a("};")
    a(f"constexpr int kSyllableCount = {len(syllables) + 1};")
    a("inline constexpr uint16_t kIndex[] = {")
    row = []
    for i, v in enumerate(table):
        row.append(f"{v:3d}")
        if len(row) == 16:
            a("    " + ",".join(row) + ",")
            row = []
    if row:
        a("    " + ",".join(row) + ",")
    a("};")
    a("static_assert(sizeof(kIndex) / sizeof(kIndex[0]) == (kLast - kFirst + 1));")
    a("inline const char* syllable(uint32_t cp) {")
    a("    if (cp < kFirst || cp > kLast) return nullptr;")
    a("    const uint16_t i = kIndex[cp - kFirst];")
    a("    return i ? kSyllables[i] : nullptr;")
    a("}")
    a("inline char first_letter(uint32_t cp) {")
    a("    const char* s = syllable(cp);")
    a("    return (s && s[0]) ? s[0] : '\\0';")
    a("}")
    a("}  // namespace pinyin_data")
    a("")
    out.write_text("\n".join(lines), encoding="utf-8")
    return covered, len(syllables), count


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--readings", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    args = p.parse_args()
    mapping, ver, date = parse_readings(args.readings)
    covered, n_syl, count = emit(mapping, ver, date, args.readings.name, args.output)
    print(f"wrote {args.output}: {covered}/{count} mapped, {n_syl} unique syllables, "
          f"{args.output.stat().st_size} bytes", file=sys.stderr)
    # A few self-checks
    assert mapping[0x554A] == "a"     # 啊
    assert mapping[0x522B] == "bie"   # 别
    assert mapping[0x91CD] == "zhong" # 重 (preferred zhòng, not chóng)
    assert mapping[0x884C] == "xing"  # 行 (preferred xíng)
    assert mapping[0x5F20] == "zhang" # 张
    assert mapping[0x7AE0] == "zhang" # 章
    assert mapping[0x4E00] == "yi"    # 一
    assert mapping[0x5317] == "bei"   # 北
    assert mapping[0x4EAC] == "jing"  # 京


if __name__ == "__main__":
    main()
