"""Generate src/patch/sites.inc, the compiled-in patch site table, from the reverse-engineered site table JSON.

Inputs (never written):
  --site-table PATH   the reverse-engineered site table JSON (env ILC_SITE_TABLE)
  --game PATH         the game folder; the exe is x64/FFXII_TZA.exe (env IVALICE_LEGACY_GAME)
  tools/sites_legacy.json  Legacy-only sites, appended after the table's rows (checked the same way)

Uses the JSON's `rva` column (RVA = VA - 0x120000), checks every expected byte string against the exe, and scans for
references into each displaced range (decoded branches, rel32/rel8 candidates, 32/64-bit values in every section).
Such a site gets the INTERIOR flag and the patch layer refuses it. PATCH ranges cover at least MinHook's 5 bytes.

Hook window: for PATCH sites `hook_len` covers the whole instructions overlapping MinHook's 5-byte jump (capstone);
bytes past the recorded length are emitted as `hook_tail` and checked too. Other policies get hook_len 0.

  python gen_site_table.py            rewrite src/patch/sites.inc
  python gen_site_table.py --check    exit 1 if the committed file differs from a fresh generation (drift)

Policy per site (what the patch engine does with it):
  PATCH    port / port-optional sites, and sites a design decision ports (PORTED_BY_DECISION): must match, may
           be installed; an OPTIONAL row (OPTIONAL_BY_DECISION, flag 0x08) that does not match is skipped instead
  REQUIRE  verify-only and retired sites that must be stock: a mismatch refuses the whole install
  GATE     verify-only site whose mismatch skips the one site it gates (IN-06a -> IN-06, FP-V1 -> FP-01,
           HD-V1..HD-V8 and HD-V12 -> HD-01, HD-V9/HD-V11 -> HD-02, HD-V10 -> HD-03, HR-V1/HR-V2 -> HR-02, HR-V3/HR-V6 -> HR-01,
           HR-V4 -> HR-03, HR-V5 -> HR-05, KR-V1 -> KR-01, OV-V1..OV-V3 -> OV-01)
  INFO     everything else (spec-gap, do-not-port, dropped, proposed, read-only discovery sites, and port sites dropped by a
           design decision): read and reported, never written, never a refusal
"""
from __future__ import annotations

import argparse
import bisect
import hashlib
import json
import os
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
COOP = HERE.parent
OUTPUT = COOP / 'src' / 'patch' / 'sites.inc'
# Legacy-only sites, appended after the table's rows so row numbers never move.
LEGACY_SITES = HERE / 'sites_legacy.json'
GENERATOR_VERSION = 2
# MinHook writes a 5-byte jmp rel32 and relocates every instruction overlapping it.
HOOK_JUMP = 5

EXPECT_BASE, EXPECT_TIMESTAMP, EXPECT_SIZE = 0x120000, 0x5DCA7FD7, 0x2F76000

# Bit names of ILC_SUBSYSTEMS. CORE = no bit (armed while installed); NONE = never written.
GROUP_SUBSYSTEM = {
    'input-isolation': 'INPUT_ISOLATION',
    'movement': 'MOVEMENT', 'berserk': 'MOVEMENT', 'interaction': 'MOVEMENT',
    'leader': 'PARTY', 'party': 'PARTY', 'transition': 'PARTY', 'loot': 'PARTY',
    'camera': 'CAMERA',
    'firewall': 'FIREWALL_MENUS', 'frontend-gate': 'FIREWALL_MENUS', 'menu': 'FIREWALL_MENUS',
    'wait': 'WAIT',
    'combat-log': 'RENDER', 'treasure-log': 'RENDER', 'hud-colour': 'RENDER', 'damage-number': 'RENDER',
    'targeting': 'TARGETS_CARDS', 'cards': 'TARGETS_CARDS',
    'game-thread': 'CORE',
    # Keep running in background is the player's setting: it acts with no guest, co-op off and while dry-armed.
    'focus': 'CORE',
    # Job growth is a gameplay rule, not co-op: it acts with co-op off, dry-armed and after the kill switch.
    'growth': 'CORE',
    # Class skills on the Quickening rows are a battle rule: solo players use them too.
    'skills': 'CORE',
    # The save lock has to hold with co-op stopped: the host's world stays in memory.
    'online': 'CORE',
    # The title menu is there with co-op off as well.
    'title': 'CORE',
    # The picture of the 3D scene has nothing to do with co-op.
    'picture': 'CORE',
    'hud': 'RENDER',
    'overlay': 'RENDER',
    'retired': 'NONE',
}
SUBSYSTEM_BY_DECISION = {
    'IN-06': ('CORE', 'the pad focus gate gives player 1 a neutral XInput state while the window is unfocused and '
                      'the game keeps running (the background setting); it must act wherever that setting does'),
    'IN-06a': ('CORE', 'the guard of IN-06 belongs with the row it gates'),
    'TL-01': ('MOVEMENT', 'chests belong with interactions (guests open them through IX-20): a fault of the overlay '
                          '(RENDER) must not bring the pause back'),
    'TL-02': ('MOVEMENT', 'chests belong with interactions, as TL-01'),
}
KIND = {'detour': 'DETOUR', 'call-redirect': 'CALL', 'imm-patch': 'IMM', 'byte-patch': 'BYTES',
        'verify-only': 'VERIFY', 'discovery-only': 'VERIFY', 'retired-must-be-stock': 'VERIFY'}
DROPPED_BY_DECISION = {
    'IN-04': 'player 1 input is written into the device fields at the finalize sites instead',
    'IN-09': 'player 1 input is written into the device fields at the finalize sites instead',
    'LD-01': 'blocking the stock leader setter would break mods that change the leader; adopt the change instead',
    'WT-01': 'Wait takes and releases pause reason 0 from the UI-tick callback (UT-01), at the call position stock '
             'Wait uses; the main-update call stays stock',
    'WT-02': '0x28F6A0 is the P1 command-tree state query; it does not stop battle time',
    'WT-03': '0x28F6A0 is the P1 command-tree state query (here for a script function); it does not stop battle '
             'time',
    'IN-07': 'keeping the game running is the background setting (FP-01, the application active byte); rewriting the '
             'focus event cannot beat the windowed poll and in exclusive fullscreen it suppresses the game own '
             'lose-focus transition',
}
# Ported although the table does not mark them port; they were live in the reference runtime.
PORTED_BY_DECISION = {
    'IX-17': 'guest NPC talk: the exact-NPC scan runs inside the consumer window with this guard armed per call',
    'IX-18': 'guest NPC talk: the exact-NPC scan runs inside the consumer window with this guard armed per call',
    'IX-19': 'guest NPC talk: the exact-NPC scan runs inside the consumer window with this guard armed per call',
    'IX-20': 'guest interactions (objects, NPC talk, shops) run in one window at the consumer call',
    'LT-01': 'walk-over loot: the ownership query answers party for a seat-controlled actor at this call only',
    'TL-01': 'chests without a pause (as Together): the treasure notice takes the combat-log '
             'presentation (mode 1) instead of the modal one (0x10000)',
    'TL-02': 'chests without a pause: the treasure record is written with pending 0 and the begin call (the open '
             'animation on the controlled actor) skipped',
}
GATES = {'IN-06a': 'IN-06',           # a mismatch skips the gated site
         'FP-V1': 'FP-01',
         # HD-01 needs its callee and every native draw function the canvas calls stock
         **{f'HD-V{k}': 'HD-01' for k in range(1, 9)}, 'HD-V12': 'HD-01',
         # the HP colour rows need the HP digits function, its call's arguments and the digit setter stock
         'HD-V9': 'HD-02', 'HD-V11': 'HD-02', 'HD-V10': 'HD-03',
         # the per-hit feed and kill reward need the code around each copy point stock
         'HR-V1': 'HR-02', 'HR-V2': 'HR-02', 'HR-V3': 'HR-01', 'HR-V6': 'HR-01', 'HR-V4': 'HR-03',
         'HR-V5': 'HR-05',
         'KR-V1': 'KR-01',
         # the present wrapper, its Present call and the renderer's device fields
         'OV-V1': 'OV-01', 'OV-V2': 'OV-01', 'OV-V3': 'OV-01',
         # the gallery block, viewer reads, chr gates and every function the copies, draw, release and close use
         'LM-V1': 'LM-12', 'LM-V2': 'LM-12', 'LM-V3': 'LM-12', 'LM-V9': 'LM-12', 'LM-V10': 'LM-12', 'LM-V11': 'LM-12',
         'RI-V1': 'RI-01', 'RI-V2': 'RI-01', 'RI-V3': 'RI-01', 'RI-V4': 'RI-01', 'RI-V5': 'RI-01', 'RI-V6': 'RI-01',
         'RI-V7': 'RI-01', 'RI-V8': 'RI-02', 'RI-V9': 'RI-02', 'RI-V10': 'RI-02', 'RI-V11': 'RI-02',
         'RI-V12': 'RI-02', 'RI-V13': 'RI-03', 'RI-V14': 'LM-12', 'RI-V15': 'LM-12', 'RI-V16': 'LM-12',
         'RI-V17': 'LM-12', 'RI-V18': 'LM-12', 'RI-V19': 'LM-12', 'RI-V20': 'LM-12', 'RI-V21': 'LM-12',
         'RI-V22': 'LM-12', 'RI-V23': 'LM-12', 'RI-V24': 'LM-12', 'RI-V25': 'LM-12', 'RI-V26': 'LM-12',
         'RI-V27': 'LM-12', 'RI-V28': 'LM-12', 'RI-V29': 'LM-12', 'RI-V30': 'LM-12', 'RI-V31': 'LM-12',
         # the dispatcher, the list's and panel's messages, every function the driver calls; the hand: the cursor pass and the
         # holder store
         **{f'IG-V{k}': 'IN-G' for k in range(1, 13)}, 'HN-V1': 'HN-1', 'HN-V2': 'HN-1',
         # every circle function the tick calls and the draw block at the hook
         **{f'MC-V{k}': 'MC-08' for k in range(1, 18)},
         # the level-up loop around both growth windows, the stat step GA-02 repeats and init's replay flag
         **{f'GA-V{k}': 'GA-01' for k in range(1, 7)},
         # the call a converted Quickening row resumes at
         'SK-V1': 'SK-01'}
# A mismatch is information. CH-V1/CH-V2: the battle log reads the chain globals only while they are stock.
# TI-V1..TI-V9: the native Target Info is given back only while all are stock. HH-V1..HH-V8 gate DN-01 and PH-V1..PH-V4
# its party-HUD reads (MP max, action gauge); each module compares them itself.
VERIFY_INFO = {'CD-01', 'CD-02', 'CH-V1', 'CH-V2', *{f'TI-V{k}' for k in range(1, 10)},
               *{f'HH-V{k}' for k in range(1, 9)}, *{f'PH-V{k}' for k in range(1, 5)},
               # a mismatch keeps the backdrop black
               'BD-01', 'BD-02', 'BD-03', 'BD-04', 'BD-06', 'BD-08', 'BD-09', 'BD-V1', 'BD-V2', 'BD-V4',
               'BD-V5', 'BD-V7',
               # a mismatch only skips the enqueue
               'AA-01@', 'AA-01', 'AA-V1', 'AA-V1b', 'AA-V2', 'AA-V2b', 'AA-V5', 'AA-V6', 'AA-V7',
               'AA-V7b',
               # a mismatch only turns the KO hold off
               'KH-01', 'KH-02', 'KH-03', 'KH-05', 'KH-06', 'KH-07', 'KH-09', 'KH-10', 'KH-12', 'KH-13',
               'KH-14', 'KH-15', 'KH-16', 'KH-17', 'KH-18', 'KH-19', 'KH-20', 'KH-21', 'KH-22',
               'KH-23', 'KH-24', 'KH-25', 'KH-26',
               # a mismatch only turns the camera clamp off
               'SC-01', 'SC-02', 'SC-03', 'SC-04', 'SC-05', 'SC-06', 'SC-07'}
# PATCH rows another mod may legitimately rewrite: a mismatch skips the row instead of refusing the install.
OPTIONAL_BY_DECISION = {
    'OV-01': 'another mod may own the present call: the overlay is then skipped (nothing is drawn and the co-op menus '
             'stay idle without a presenter) instead of refusing every co-op hook',
    'DN-01': 'another mod may own the window draw at this point: the row is then skipped and the vanilla windows the '
             'overlay replaces keep drawing (the diorama and the vanilla HUD hide stay off) instead of refusing every '
             'co-op hook',
    'OH-01': 'if another mod rewrote this point, the HP bars over heads stay as in the game, and nothing else is refused',
    'HD-01': "Vision's No Combat Log NOPs this call: the frame hook is then skipped (nothing is drawn and the co-op "
             'menus stay idle without a presenter) instead of refusing every co-op hook',
    'HD-02': 'the low-HP glow is cosmetic: if another mod rewrote the HP digits call, the native colour stays and '
             'nothing else is refused',
    'HD-03': 'the low-HP glow is cosmetic: if another mod rewrote the digit setter call, the native colour stays and '
             'nothing else is refused',
    'TI-01': 'another mod may own the native TARGET INFO open call: the row is then skipped and the native window '
             'keeps opening under the co-op Target Info, instead of refusing every co-op hook',
    'WM-01': 'the seat diamonds are cosmetic: if another mod rewrote the overhead pass call, no diamond is drawn and '
             'nothing else is refused',
    'IX-21': "the guests' interaction prompt is cosmetic: if another mod rewrote the prompt drawer call, guests get "
             'no marker (P1 keeps the native one) and nothing else is refused',
    'RG-01': 'the cleave gate only touches the stock target list: if another mod rewrote its ring call, the stock rings '
             'stay (Attack included) and nothing else is refused',
    'LG-01': "the battle log feed is a copy of the message emitter's arguments: if another mod hooked its entry, the row "
             'is skipped and the log builds its lines from HP and status diffs alone, instead of refusing every co-op '
             'hook',
    'HR-01': 'the per-hit bracket only copies: if another mod hooked the hit function, amounts are not pinned to their '
             'hit and the battle log keeps HP diffs, instead of refusing every co-op hook',
    'HR-02': 'the per-hit outcome only copies: if another mod rewrote it, the battle log shows no outcome tags, instead '
             'of refusing every co-op hook',
    'HR-03': 'exact numbers only copy: if another mod hooked the number pop-up, amounts come from HP diffs, instead of '
             'refusing every co-op hook',
    'HR-05': 'the per-hit bracket only copies: if another mod rewrote the common exit, amounts are not pinned, instead '
             'of refusing every co-op hook',
    'KR-01': 'the kill reward only copies: if another mod hooked the EXP and LP pop-up, the kill line has no EXP or LP, '
             'instead of refusing every co-op hook',
    'TL-01': 'chests to the log: if another mod rewrote the notice presentation store, chests stay stock (TL-02 is '
             'then not armed either) instead of refusing every co-op hook',
    'TL-02': 'chests to the log: if another mod rewrote the treasure begin call, chests stay stock (TL-01 is then not '
             'armed either) instead of refusing every co-op hook',
    'LM-12': "the main menu's live models are cosmetic: if another mod rewrote the gallery query call, the menu keeps "
             'its frozen backdrop and nothing else is refused',
    'RI-01': "the main menu's party stage is cosmetic: if another mod rewrote the refraction copy call in the 3D "
             'callback, the menu keeps its stock backdrop and nothing else is refused',
    'RI-02': "the main menu's party stage is cosmetic: if another mod rewrote the menu-chr tick call, the stage is off "
             'and nothing else is refused',
    'RI-03': "the main menu's party stage is cosmetic: if another mod rewrote the close test call, the stage is off "
             'and nothing else is refused',
    'IN-G': 'if another mod rewrote the input dispatcher call, the vanilla main menu keeps its input and nothing else '
            'is refused',
    'IN-G2': 'if another mod rewrote the unpaused input dispatcher call, the vanilla main menu keeps its input and '
             'nothing else is refused',
    'HN-1': 'the hand is cosmetic: if another mod rewrote the cursor draw call, the hand stays and nothing else is '
            'refused',
    'GA-01': 'if another mod rewrote the level-up step at this point, job growth is off (every member grows '
             'natively) and nothing else is refused',
    'GA-02': 'if another mod rewrote the level-up step at this point, job growth is off (every member grows '
             'natively) and nothing else is refused',
    'SK-01': 'if another mod rewrote the action step at this point, the Quickening rows stay cinematic (STATUS does not '
             'report SKILLS) and nothing else is refused',
    'SK-02': 'if another mod rewrote the stick lock at this point, the leader can still walk during its own class skill '
             'and nothing else is refused',
    **dict.fromkeys(('SV-01', 'SV-02', 'SV-03'), "if another mod rewrote this point, nobody can enter a host's world (their own saves could not be kept safe) and nothing else is refused"),
    **dict.fromkeys([f'WH-{k:02}' for k in range(1, 16)], "if another mod rewrote this point, nobody can enter a host's world (their own game would decide beside the host's) and nothing else is refused"),
    'WH-16': "if another mod rewrote this point, friends see foes of their own beside the host's, and nothing else is refused",
    'WH-17': "if another mod rewrote this point, friends see chests of their own, and nothing else is refused",
    **dict.fromkeys(('WH-18', 'WH-19'), "if another mod rewrote this point, a friend's game opens its own Game Over over the host's world, and nothing else is refused"),
    'WS-01': "if another mod rewrote this point, friends keep the world they came into when the host loads another save, and nothing else is refused",
    'WK-01': "if another mod rewrote this point, the units of a friend's game stand where they are until they are put to their places, and nothing else is refused",
    'TM-01': "if another mod rewrote this point, the title keeps the game's own menu, and nothing else is refused",
    'MP-01': 'if another mod rewrote this point, L3 opens the map over the field as in the game, and nothing else is refused',
    **dict.fromkeys(('SP-01', 'SP-02'), 'if another mod rewrote this point, a press changes only the own speed, which the shared speed puts back, and nothing else is refused'),
    'PW-01': "if another mod rewrote this call, a friend's statuses run on while the host is in a menu, and nothing else is refused",
    **dict.fromkeys(('PW-02', 'PW-03', 'PW-04', 'PW-05', 'PW-06'),
                    "if another mod rewrote this point, the host's world stands while the main menu is open, as in the game, and nothing else is refused"),
    **dict.fromkeys(('PW-07', 'PW-08'),
                    "if another mod rewrote this point, the host's world stands while the host talks, as in the game, and nothing else is refused"),
    'MT-01': "if another mod rewrote this call, a friend's weather can differ from the host's, and nothing else is refused",
    'MT-02': "if another mod rewrote this call, a friend goes into the next area once the host stands in it, and nothing else is refused",
    'LK-01': "if another mod rewrote this call, the picture stays the game's own, and nothing else is refused",
    'FP-05': 'if another mod rewrote this call, two copies of the game on one PC shake the same controller, and nothing else is refused',
    'SV-04': 'if another mod rewrote the autosave test, a locked game still goes through an autosave that writes nothing',
    'MC-08': 'per-seat target circles are cosmetic: if another mod rewrote the draw call or a circle function, the '
             'single target circle stays and nothing else is refused',
}
# Reviewed as harmless, with the reason.
INTERIOR_WAIVED: dict[str, str] = {
    'SK-02': 'the dword at .text+0xb2a45 is the opcode and rel32 of the jmp at VA 0x1D3A45, not a reference',
    'WH-05': 'the 83 values in .rdata are the last digits of numbers kept as text ("4180" and a zero), not pointers',
    'WH-11': 'the dwords at .text+0x248c38 and .text+0x317898 are the operand [rsp + 0x1140] of two moves',
    'PW-07': 'the dwords are the nop 0f 1f 00 in front of aligned code with the byte before it, not references',
}

# Every value found that points inside a site, for --notes.
NOTES: list[str] = []

FLAG_INTERIOR = 0x01
FLAG_DROPPED = 0x02
FLAG_RIPREL = 0x04
FLAG_OPTIONAL = 0x08


class Image:
    def __init__(self, path: Path):
        self.data = path.read_bytes()
        b = self.data
        p = struct.unpack_from('<I', b, 60)[0]
        if b[:2] != b'MZ' or b[p:p + 4] != b'PE\0\0':
            raise ValueError(f'{path} is not a PE file')
        self.timestamp = struct.unpack_from('<I', b, p + 8)[0]
        count = struct.unpack_from('<H', b, p + 6)[0]
        optional = struct.unpack_from('<H', b, p + 20)[0]
        o = p + 24
        if struct.unpack_from('<H', b, o)[0] != 0x20B:
            raise ValueError('not PE32+')
        self.base = struct.unpack_from('<Q', b, o + 24)[0]
        self.size_of_image = struct.unpack_from('<I', b, o + 56)[0]
        self.pdata_dir = struct.unpack_from('<II', b, o + 112 + 8 * 3)
        self.sections = []
        for i in range(count):
            s = o + optional + 40 * i
            name = b[s:s + 8].rstrip(b'\0').decode('ascii', 'replace')
            vsize, rva, rsize, offset = struct.unpack_from('<4I', b, s + 8)
            self.sections.append((name, rva, vsize, offset, rsize))

    def read(self, rva: int, size: int) -> bytes:
        for _, srva, vsize, offset, rsize in self.sections:
            if srva <= rva and rva + size <= srva + max(vsize, rsize):
                start = rva - srva
                chunk = self.data[offset + start: offset + min(start + size, rsize)]
                return chunk + bytes(size - len(chunk))
        raise ValueError(f'rva {rva:#x} (+{size}) is outside every section')

    def section(self, name: str):
        for sec in self.sections:
            if sec[0] == name:
                return sec
        raise ValueError(f'no {name} section')

    def functions(self) -> list[tuple[int, int]]:
        rva, size = self.pdata_dir
        raw = self.read(rva, size)
        out = [struct.unpack_from('<II', raw, i)[0:2] for i in range(0, size - size % 12, 12)]
        return sorted((b, e) for b, e in out if b and e > b)


def parse_hex(text: str) -> bytes:
    return bytes(int(t, 16) for t in text.split())


def interior_references(image: Image, sites: list[dict]) -> dict[str, list[str]]:
    """References that land strictly inside a displaced range: (va, va + length)."""
    from capstone import CS_ARCH_X86, CS_MODE_64, Cs, CS_GRP_JUMP, CS_GRP_CALL
    import numpy as np

    cs = Cs(CS_ARCH_X86, CS_MODE_64)
    cs.detail = True
    interior: dict[int, str] = {}
    for site in sites:
        rva, length = int(site['rva'], 16), site['length']
        for k in range(1, length):
            interior[rva + k] = site['id']
    found: dict[str, set[str]] = {site['id']: set() for site in sites}
    functions = image.functions()
    starts = [b for b, _ in functions]

    def function_of(rva: int):
        i = bisect.bisect_right(starts, rva) - 1
        if i >= 0 and functions[i][0] <= rva < functions[i][1]:
            return functions[i]
        return None

    boundary_cache: dict[tuple[int, int], tuple[set[int], list[tuple[int, int]]]] = {}

    def decode_function(fn):
        """Linear decode of one .pdata function: instruction starts and (insn rva, branch target rva)."""
        if fn not in boundary_cache:
            begin, end = fn
            code = image.read(begin, end - begin)
            boundaries, branches = set(), []
            for insn in cs.disasm(code, begin):
                boundaries.add(insn.address)
                if (insn.group(CS_GRP_JUMP) or insn.group(CS_GRP_CALL)) and insn.operands and \
                        insn.operands[0].type == 2:  # X86_OP_IMM
                    branches.append((insn.address, insn.operands[0].imm))
            boundary_cache[fn] = (boundaries, branches)
        return boundary_cache[fn]

    # 1. Every branch inside the functions that contain a site.
    for site in sites:
        fn = function_of(int(site['rva'], 16))
        if fn is None:
            continue
        _, branches = decode_function(fn)
        for at, target in branches:
            if target in interior:
                found[interior[target]].add(f'branch at rva {at:#x} -> {target:#x}')

    # 2. rel32 / rel8 branch candidates anywhere in .text, confirmed by decoding the containing function.
    _, text_rva, text_vsize, text_off, text_rsize = image.section('.text')
    text = np.frombuffer(image.data[text_off:text_off + text_rsize], dtype=np.uint8)
    keys = np.array(sorted(interior), dtype=np.int64)
    n = len(text)

    def rel32_at(k: int):
        """For every position p, the signed 32-bit value stored at p + k."""
        m = n - k - 3
        value = (text[k:k + m].astype(np.int64) | (text[k + 1:k + 1 + m].astype(np.int64) << 8) |
                 (text[k + 2:k + 2 + m].astype(np.int64) << 16) | (text[k + 3:k + 3 + m].astype(np.int64) << 24))
        return np.where(value >= 1 << 31, value - (1 << 32), value)

    candidates = []
    rel_after_1 = rel32_at(1)   # E8/E9 rel32 at +1, length 5
    pos = np.arange(len(rel_after_1), dtype=np.int64)
    target = text_rva + pos + 5 + rel_after_1
    mask = np.isin(target, keys) & ((text[:len(pos)] == 0xE8) | (text[:len(pos)] == 0xE9))
    candidates += [(int(p), int(t)) for p, t in zip(pos[mask], target[mask])]
    rel_after_2 = rel32_at(2)   # 0F 8x rel32 at +2, length 6
    pos2 = np.arange(len(rel_after_2), dtype=np.int64)
    target2 = text_rva + pos2 + 6 + rel_after_2
    first, second = text[:len(pos2)], text[1:len(pos2) + 1]
    mask2 = np.isin(target2, keys) & (first == 0x0F) & (second >= 0x80) & (second <= 0x8F)
    candidates += [(int(p), int(t)) for p, t in zip(pos2[mask2], target2[mask2])]
    rel8 = text[1:].astype(np.int64)
    rel8 = np.where(rel8 >= 128, rel8 - 256, rel8)
    pos8 = np.arange(len(rel8), dtype=np.int64)
    target8 = text_rva + pos8 + 2 + rel8
    op = text[:len(pos8)]
    mask8 = np.isin(target8, keys) & ((op == 0xEB) | ((op >= 0x70) & (op <= 0x7F)) | ((op >= 0xE0) & (op <= 0xE3)))
    candidates += [(int(p), int(t)) for p, t in zip(pos8[mask8], target8[mask8])]
    own_boundaries = {}
    for site in sites:
        rva = int(site['rva'], 16)
        for insn in cs.disasm(parse_hex(site['expected']), rva):
            own_boundaries[insn.address] = site['id']
    for offset, tgt in candidates:
        at = text_rva + offset
        if at in interior and at not in own_boundaries:
            continue  # bytes inside a displaced instruction
        fn = function_of(at)
        if fn is None:
            found[interior[tgt]].add(f'possible branch at rva {at:#x} (outside .pdata) -> {tgt:#x}')
            continue
        boundaries, _ = decode_function(fn)
        if at in boundaries:
            found[interior[tgt]].add(f'branch at rva {at:#x} -> {tgt:#x}')

    operands: dict[str, set[str]] = {site['id']: set() for site in sites}
    cs_detail = Cs(CS_ARCH_X86, CS_MODE_64)
    cs_detail.detail = True

    def operand_field(rva: int) -> bool:
        """True if rva is inside a linearly decoded instruction and starts its rel32/disp32 field or is unaligned
        (MSVC jump tables are aligned): operand bytes, not a table entry."""
        fn = function_of(rva)
        if fn is None:
            return False
        begin, end = fn
        for insn in cs_detail.disasm(image.read(begin, end - begin), begin):
            if insn.address <= rva < insn.address + insn.size:
                off = rva - insn.address
                if off >= 1 and rva % 4:
                    return True
                return (insn.disp_size == 4 and insn.disp_offset == off) or                     (insn.imm_size == 4 and insn.imm_offset == off and
                     (insn.group(CS_GRP_JUMP) or insn.group(CS_GRP_CALL)))
        return False

    # 3. 32-bit RVA and 64-bit VA values anywhere in the mapped sections (jump tables, scope tables, pointers).
    for name, srva, vsize, offset, rsize in image.sections:
        raw = image.data[offset:offset + rsize]
        arr = np.frombuffer(raw, dtype=np.uint8).astype(np.int64)
        if len(arr) < 8:
            continue
        v32 = arr[:-3] | (arr[1:-2] << 8) | (arr[2:-1] << 16) | (arr[3:] << 24)
        for p in np.nonzero(np.isin(v32, keys))[0]:
            value = int(v32[p])
            if name == '.text' and operand_field(srva + int(p)):
                operands[interior[value]].add(f'dword {value:#x} at {name}+{int(p):#x} lies in the operand '
                                              'bytes of a decoded instruction')
                continue
            found[interior[value]].add(f'dword {value:#x} at {name}+{int(p):#x}')
        vas = keys + image.base
        hits = np.nonzero(np.isin(v32, vas))[0]
        for p in hits:
            if p + 8 <= len(arr) and int(arr[p + 4]) == 0 and int(arr[p + 5]) == 0 and \
                    int(arr[p + 6]) == 0 and int(arr[p + 7]) == 0:
                va = int(v32[p])
                found[interior[va - image.base]].add(f'qword VA {va:#x} at {name}+{int(p):#x}')
    return {k: sorted(v) for k, v in found.items()}, {k: sorted(v) for k, v in operands.items()}


def hook_window(image: Image, rva: int) -> int:
    """Bytes of the whole instructions starting at rva that cover MinHook's 5-byte jump."""
    from capstone import CS_ARCH_X86, CS_MODE_64, Cs

    total = 0
    for insn in Cs(CS_ARCH_X86, CS_MODE_64).disasm(image.read(rva, 32), rva):
        total += insn.size
        if total >= HOOK_JUMP:
            return total
    raise ValueError(f'rva {rva:#x}: cannot decode {HOOK_JUMP} bytes of whole instructions')


def short_purpose(text: str) -> str:
    text = re.split(r'[.(:;]', text or '', maxsplit=1)[0].strip()
    words = text.split()
    return ' '.join(words[:7])


def build_rows(table: dict, image: Image) -> list[dict]:
    ids = [s['id'] for s in table['sites']]
    rows = []
    for site in table['sites']:
        sid = site['id']
        rva = int(site['rva'], 16)
        va = int(site['va'], 16)
        if va - EXPECT_BASE != rva:
            raise ValueError(f'{sid}: rva {rva:#x} != va {va:#x} - image base')
        if not 0 < rva < EXPECT_SIZE:
            raise ValueError(f'{sid}: rva {rva:#x} outside the image')
        expected = parse_hex(site['expected'])
        if len(expected) != site['length']:
            raise ValueError(f'{sid}: expected bytes {len(expected)} != length {site["length"]}')
        disk = image.read(rva, len(expected))
        if disk != expected:
            raise ValueError(f'{sid}: exe bytes {disk.hex(" ")} != expected {expected.hex(" ")}')
        legacy, kind = site['legacy'], site['kind']
        flags = 0
        gate = ''
        if legacy in ('port', 'port-optional') or sid in PORTED_BY_DECISION:
            policy = 'PATCH'
            if sid in DROPPED_BY_DECISION:
                policy, flags = 'INFO', flags | FLAG_DROPPED
        elif sid in GATES:
            policy, gate = 'GATE', GATES[sid]
            if gate not in ids:
                raise ValueError(f'{sid}: gated site {gate} is not in the table')
        elif legacy == 'verify-only' and sid not in VERIFY_INFO:
            policy = 'REQUIRE'
        elif kind == 'retired-must-be-stock':
            policy = 'REQUIRE'
        else:
            policy = 'INFO'
        if site.get('rip_relative_in_displaced'):
            flags |= FLAG_RIPREL
        if sid in OPTIONAL_BY_DECISION:
            if policy != 'PATCH':
                raise ValueError(f'{sid}: only a PATCH row can be optional')
            flags |= FLAG_OPTIONAL
        if site['group'] not in GROUP_SUBSYSTEM:
            raise ValueError(f'{sid}: group {site["group"]} has no subsystem mapping')
        if kind not in KIND:
            raise ValueError(f'{sid}: kind {kind} unknown')
        hook_len, tail = 0, b''
        if policy == 'PATCH':
            hook_len = hook_window(image, rva)
            tail = image.read(rva + len(expected), hook_len - len(expected)) if hook_len > len(expected) else b''
        subsystem = SUBSYSTEM_BY_DECISION[sid][0] if sid in SUBSYSTEM_BY_DECISION else GROUP_SUBSYSTEM[site['group']]
        rows.append({'id': sid, 'rva': rva, 'length': len(expected), 'expected': expected,
                     'hook_len': hook_len, 'hook_tail': tail,
                     'kind': KIND[kind], 'policy': policy, 'subsystem': subsystem,
                     'flags': flags, 'gate': gate, 'group': site['group'], 'legacy': legacy,
                     'purpose': short_purpose(site.get('purpose', ''))})
    return rows


def source_digest(table: dict) -> str:
    """Digest of exactly the JSON fields the generator reads, so unrelated edits are not drift."""
    keep = ['id', 'group', 'kind', 'legacy', 'va', 'rva', 'length', 'expected', 'rip_relative_in_displaced',
            'purpose']
    projection = {'build': {k: table['build'][k] for k in ('sha256', 'image_base', 'pe_timestamp',
                                                             'size_of_image')},
                  'sites': [{k: s.get(k) for k in keep} for s in table['sites']]}
    return hashlib.sha256(json.dumps(projection, sort_keys=True).encode()).hexdigest()


def c_bytes(data: bytes) -> str:
    return '"' + ''.join(f'\\x{b:02X}' for b in data) + '"'


def render(table: dict, image: Image) -> str:
    build = table['build']
    if (int(build['image_base'], 16), int(build['pe_timestamp'], 16), int(build['size_of_image'], 16)) != \
            (EXPECT_BASE, EXPECT_TIMESTAMP, EXPECT_SIZE):
        raise ValueError('site table build identity is not the pinned 1.0.4.0 build')
    if (image.base, image.timestamp, image.size_of_image) != (EXPECT_BASE, EXPECT_TIMESTAMP, EXPECT_SIZE):
        raise ValueError('exe identity is not the pinned build')
    sha = hashlib.sha256(image.data).hexdigest()
    if sha != build['sha256']:
        raise ValueError(f'exe SHA-256 {sha} != site table {build["sha256"]}')
    rows = build_rows(table, image)
    patch_ids = {r['id'] for r in rows if r['policy'] == 'PATCH'}
    scan = [dict(s, length=max(s['length'], HOOK_JUMP)) if s['id'] in patch_ids else s for s in table['sites']]
    refs, operand_notes = interior_references(image, scan)
    index = {r['id']: i for i, r in enumerate(rows)}
    lines = [
        '// GENERATED by native/coop/tools/gen_site_table.py from the site table. Do not edit by hand.',
        f'// generator-version: {GENERATOR_VERSION}',
        f'// source-digest: {source_digest(table)}',
        f'// exe-sha256: {sha}',
        '// Columns: id, rva (added to the module base; never a VA), length, kind, policy, subsystem, flags,',
        '//          gated site index (or ILC_SITE_NO_GATE), expected original bytes, hook_len (PATCH: whole',
        '//          instructions under the 5-byte hook jump; else 0), hook_tail (pinned bytes past length up to',
        '//          hook_len), purpose (short).',
        '// Flags: 0x01 INTERIOR (a reference lands inside the displaced range: never relocated),',
        '//        0x02 DROPPED by a design decision, 0x04 RIP-relative operand in the displaced bytes,',
        '//        0x08 OPTIONAL (PATCH: a mismatch skips the row instead of refusing the install).',
        '',
        f'#define ILC_SITE_COUNT {len(rows)}',
        f'#define ILC_SITE_BUILD_IMAGE_BASE 0x{EXPECT_BASE:X}ull',
        f'#define ILC_SITE_BUILD_TIMESTAMP 0x{EXPECT_TIMESTAMP:X}u  // NOTADDR: PE header TimeDateStamp',
        f'#define ILC_SITE_BUILD_SIZE_OF_IMAGE 0x{EXPECT_SIZE:X}u  // NOTADDR: SizeOfImage',
        '',
        '#define ILC_SITE_LIST(X) \\',
    ]
    interior_notes = []
    for r in rows:
        flags = r['flags']
        hits = refs.get(r['id'], [])
        if hits and r['id'] not in INTERIOR_WAIVED:
            flags |= FLAG_INTERIOR
            interior_notes.append((r['id'], hits))
        gate = str(index[r['gate']]) if r['gate'] else 'ILC_SITE_NO_GATE'
        purpose = r['purpose'].replace('\\', '/').replace('"', "'")
        lines.append(f'    X("{r["id"]}", 0x{r["rva"]:06X}u, {r["length"]}, ILC_SITE_KIND_{r["kind"]}, '
                     f'ILC_SITE_POLICY_{r["policy"]}, ILC_SITE_SUBSYS_{r["subsystem"]}, 0x{flags:02X}, {gate}, '
                     f'{c_bytes(r["expected"])}, {r["hook_len"]}, {c_bytes(r["hook_tail"])}, "{purpose}") \\')
    NOTES[:] = [f'{sid}: {hit} (flagged INTERIOR)' for sid, hits in interior_notes for hit in hits]
    NOTES.extend(f'{sid}: {note} (not flagged)' for sid, notes in operand_notes.items() for note in notes)
    return '\n'.join(lines) + '\n\n'   # the last row ends in a backslash


def resolve_inputs(args) -> tuple[Path, Path]:
    table = args.site_table or os.environ.get('ILC_SITE_TABLE')
    game = args.game or os.environ.get('IVALICE_LEGACY_GAME')
    if not table:
        raise SystemExit('no site table: pass --site-table or set ILC_SITE_TABLE')
    if not game:
        raise SystemExit('no game folder: pass --game or set IVALICE_LEGACY_GAME')
    return Path(table), Path(game) / 'x64' / 'FFXII_TZA.exe'


def generate(table_path: Path, exe_path: Path) -> str:
    table = json.loads(table_path.read_text(encoding='utf-8'))
    return render(with_legacy_sites(table), Image(exe_path))


def with_legacy_sites(table: dict) -> dict:
    """The table plus LEGACY_SITES appended after its rows (ids must be new; the rows are checked like any other)."""
    extra = json.loads(LEGACY_SITES.read_text(encoding='utf-8'))['sites']
    known = {s['id'] for s in table['sites']}
    for site in extra:
        if site['id'] in known:
            raise ValueError(f'{LEGACY_SITES.name}: {site["id"]} is already in the site table')
        known.add(site['id'])
    return dict(table, sites=list(table['sites']) + extra)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--site-table', type=Path)
    parser.add_argument('--game', type=Path)
    parser.add_argument('--check', action='store_true', help='fail if the committed sites.inc is stale')
    parser.add_argument('--out', type=Path, default=OUTPUT)
    parser.add_argument('--notes', action='store_true', help='print every value that points inside a site, write nothing')
    args = parser.parse_args(argv)
    table_path, exe_path = resolve_inputs(args)
    text = generate(table_path, exe_path)
    if args.notes:
        print('\n'.join(NOTES))
        return 0
    if args.check:
        current = args.out.read_bytes().decode('utf-8').replace('\r\n', '\n') if args.out.is_file() else None
        if current != text:
            print(f'site table drift: {args.out.name} differs from a fresh generation; '
                  'run tools/gen_site_table.py after an intended change', file=sys.stderr)
            return 1
        print('site table: current')
        return 0
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(text.encode('utf-8'))
    print(f'wrote {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
