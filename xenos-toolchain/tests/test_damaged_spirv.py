#!/usr/bin/env python3
"""Damaged SPIR-V is refused with an error: it neither crashes the compiler nor takes all the memory there is.

A cycle of branches with no OpLoopMerge made the unroller call itself till the stack ran out (xsdk:src/xsc_unroll.c,
walk), or walk on till the memory did, and a corrupt id bound or loop count asked for gigabytes. The parser now refuses
ids past the bound, a bound past SPIR-V's own limit (SPIR-V 1.0, section 2.17) and anything read before it's made
(src/xsc_spirv.c, check_ids), and one compile may take 256 MB (src/xsc_memory.c).

Each shader here is one of testdata's with some words changed, compiled in a child that may have 1 GB and 10 seconds,
and must be refused, for what's wrong with it, in under 300 MB. Then all of testdata is compiled, and none of it may be
refused as damaged.
"""
import os
import resource
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

import xsc.native as native  # noqa: E402

TESTDATA = ROOT / "xsc" / "testdata"
ADDRESS_BYTES = 1 << 30
CPU_SECONDS = 10
PEAK_KB = 300 * 1024
HEADER_WORDS = 5
BOUND = 3

OP_TYPE_VECTOR = 23
OP_TYPE_ARRAY = 28
OP_TYPE_POINTER = 32
OP_CONSTANT = 43
OP_STORE = 62
OP_F_ADD = 129
OP_LABEL = 248
OP_BRANCH = 249
OP_BRANCH_CONDITIONAL = 250

TOO_BIG = "a shader that takes more than 256 MB to compile"
CYCLE = "a branch back to a block without an OpLoopMerge"
IDS = "an id past the module's bound, made after it's read or made twice"
DAMAGE_ERRORS = (TOO_BIG, CYCLE, IDS, "an id bound of", "result id")


def words_of(name):
    data = (TESTDATA / f"{name}.spv").read_bytes()
    return list(struct.unpack(f"<{len(data) // 4}I", data))


def instructions(words, opcode):
    """Where each instruction of the opcode starts."""
    at = HEADER_WORDS
    while at < len(words):
        if words[at] & 0xFFFF == opcode:
            yield at
        at += words[at] >> 16


def branching_back(name, opcode, word, back, which=0):
    """The shader with a target of its which-th branch of the opcode now the block it ends, or the back-th before that:
    a cycle, with no OpLoopMerge."""
    words = words_of(name)
    at = list(instructions(words, opcode))[which]
    labels = [words[label + 1] for label in instructions(words, OP_LABEL) if label < at]
    words[at + word] = labels[-1 - back]
    return words


def with_bound(name, bound):
    words = words_of(name)
    words[BOUND] = bound
    return words


def with_word(name, opcode, word, value, which=0):
    """The shader with a word of its which-th instruction of the opcode changed; value is a word, or made from the
    instruction's."""
    words = words_of(name)
    at = list(instructions(words, opcode))[which]
    words[at + word] = value(words[at:]) if callable(value) else value
    return words


def with_length(name, length):
    """The shader's first array as long as length."""
    words = words_of(name)
    count = words[next(instructions(words, OP_TYPE_ARRAY)) + 3]
    for at in instructions(words, OP_CONSTANT):
        if words[at + 2] == count:
            words[at + 3] = length
    return words


def with_counts(name, count):
    """The shader with each int constant past 1, its loops' counts, now count."""
    words = words_of(name)
    for at in instructions(words, OP_CONSTANT):
        if 1 < words[at + 3] < 100:
            words[at + 3] = count
    return words


def own_result(result_word):
    return lambda instruction: instruction[result_word]


DAMAGED = [
    ("an if whose arm is its own block", branching_back("vk_point_size_before.vert", OP_BRANCH_CONDITIONAL, 2, 0),
     CYCLE),
    ("an arm that branches back to its if", branching_back("vk_point_size_before.vert", OP_BRANCH, 1, 1), CYCLE),
    ("a pixel shader's", branching_back("vk_int_input_flow.frag", OP_BRANCH, 1, 1), CYCLE),
    ("a block that branches to the one before", branching_back("vk_int_input_flow.frag", OP_BRANCH, 1, 1, 1), CYCLE),
    ("a loop in a loop, 4095 passes each", with_counts("loop_nested.frag", 4095), TOO_BIG),
    ("an id bound of 31 million", with_bound("vk_stage_block.frag", 0x1E00000), "an id bound of"),
    ("an id bound below its ids", with_bound("vk_stage_block.frag", 20), "result id"),
    ("an array of 2^31 - 1 between stages", with_length("vk_stage_array.frag", 0x7FFFFFFF), "more than 32 locations"),
    ("a vector of itself", with_word("vk_stage_block.frag", OP_TYPE_VECTOR, 2, own_result(1)), IDS),
    ("an array of itself", with_word("vk_stage_array.frag", OP_TYPE_ARRAY, 2, own_result(1)), IDS),
    ("a pointer to itself", with_word("vk_stage_array.frag", OP_TYPE_POINTER, 3, own_result(1)), IDS),
    ("a sum of itself", with_word("vk_stage_array.frag", OP_F_ADD, 3, own_result(2)), IDS),
    ("a value past the bound", with_word("vk_stage_array.frag", OP_STORE, 2, 0x10000000), IDS),
]


def compiled(words, optimize):
    """What a child makes of the shader: "compiled", its error or the signal that ended it, and its peak in KB."""
    read, write = os.pipe()
    child = os.fork()
    if not child:
        os.close(read)
        resource.setrlimit(resource.RLIMIT_AS, (ADDRESS_BYTES, ADDRESS_BYTES))
        resource.setrlimit(resource.RLIMIT_CPU, (CPU_SECONDS, CPU_SECONDS))
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        try:
            native.compile_spirv(struct.pack(f"<{len(words)}I", *words), 64, 64, optimize=optimize)
            text = "compiled"
        except Exception as error:  # noqa: BLE001
            text = f"refused: {error}"
        os.write(write, text.encode()[:4000])
        os._exit(0)
    os.close(write)
    with os.fdopen(read, "rb") as pipe:
        text = pipe.read().decode(errors="replace")
    _, status, usage = os.wait4(child, 0)
    if os.WIFSIGNALED(status):
        text = f"killed by signal {os.WTERMSIG(status)}"
    return text, usage.ru_maxrss


def check_damaged(label, words, reason):
    ok = True
    for optimize in (False, True):
        text, peak = compiled(words, optimize)
        right = text.startswith("refused") and reason in text and peak <= PEAK_KB
        print(f"  {'PASS' if right else 'FAIL'} {label}, optimiser {'on' if optimize else 'off'}: "
              f"{text[:160]}, {peak // 1024} MB")
        ok = ok and right
    return ok


def check_testdata():
    paths = sorted(TESTDATA.rglob("*.spv"))
    damaged = []
    for path in paths:
        try:
            native.compile_spirv(path.read_bytes(), 64, 64, optimize=True)
        except Exception as error:  # noqa: BLE001
            if any(reason in str(error) for reason in DAMAGE_ERRORS):
                damaged.append(f"{path.name}: {error}")
    print(f"  {'FAIL' if damaged else 'PASS'} testdata: "
          + (damaged[0] if damaged else f"none of {len(paths)} shaders refused as damaged"))
    return not damaged


def main():
    results = [check_damaged(*case) for case in DAMAGED] + [check_testdata()]
    if not all(results):
        raise SystemExit("FAILED")
    print("OK")


if __name__ == "__main__":
    main()
