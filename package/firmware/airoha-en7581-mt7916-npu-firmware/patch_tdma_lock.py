#!/usr/bin/env python3
"""
98K Airoha EN7581 MT7916 NPU RV32 固件微补丁生成器与校验工具：
为 tdma_tx_enq (0x8400a82e) 注入硬件阻塞互斥锁 (lock_id=10)、pkt_idx 越界防护
(0..2999，越界返回 0 避免毒化 pkt_free) 与包长防下溢护栏，并在写描述符与写硬件
门铃 TDMA1_CTX (0x1fb50818) 之间插入跨总线 fence iorw, iorw，根治多核并发与
乱序导致的 PSE Port 7 死锁。
"""

import argparse
import hashlib
import pathlib
import struct

VMA_BASE = 0x84000000
ORIG_SIZE = 98260  # 0x17fd4
CALL_SITE_OFF = 0x5BFA  # VMA 0x84005bfa
ORIG_CALL_INSN = 0x435040EF  # jal ra, 0x8400a82e
DOORBELL_SITE_OFF = 0xA8E6  # VMA 0x8400a8e6
ORIG_DOORBELL_INSN = 0x1FB51737  # lui a4, 0x1fb51
DOORBELL_RET_VMA = 0x8400A8EA

TRAMP_OFF = 0x3F000  # VMA 0x8403F000（严格在 256KB 边界以内，高于 8 核栈顶 0x84038000 留 28KB 保护带）
TRAMP_VMA = VMA_BASE + TRAMP_OFF
DOORBELL_TRAMP_VMA = TRAMP_VMA + 0x8C  # VMA 0x8403f08c
TDMA_TX_ENQ_VMA = 0x8400A82E
HW_LOCK_VMA = 0x8400476E
HW_UNLOCK_VMA = 0x840047D6
LOCK_ID = 10
PKT_POOL_SIZE = 3000

# PR #140 tdma_length_guard.py: 在 0x5B50 原地拦截 len <= 0 的 16-bit 下溢（bge zero, a1, 0x84005c00），防止脏长度流入后续统计/截断逻辑
TDMA_LEN_GUARD_OFF = 0x5B50
TDMA_LEN_GUARD_ORIG = bytes.fromhex("b305c84097e78fba83c757c7f915c205918bc181")
TDMA_LEN_GUARD_REP = bytes.fromhex("b305c840f9156355b00a97e78fba83c7f7c6918b")

# PR #140 pipeline_order.py: 双核 RX 交接顺序修复与 RV32 fence（先写包长再发布 ready buffer ID，读完槽位再释放）
PIPELINE_REPLACEMENTS = (
    (
        0x7FF8,
        bytes.fromhex("0357a10023a03701239297000507420741832315e100"),
        bytes.fromhex("239297000f00100323a037010357a10005072315e100"),
    ),
    (
        0x8DBE,
        bytes.fromhex("03a709008357e1008e07ba978043e30b94fe0357e10003db47000507420741832317e1000357e1006314e9002317010084c323920700"),
        bytes.fromhex("03a709008357e1008e07ba978043e30b94fe0f0030020357e10003db470005072317e1000357e1006314e900231701000f00100384c3"),
    ),
)

REGS = [
    "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2",
    "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
    "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7",
    "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6",
]


def sext(val: int, bits: int) -> int:
    return val - (1 << bits) if (val & (1 << (bits - 1))) else val


def enc_u(opcode: int, rd: int, imm20: int) -> int:
    return ((imm20 & 0xFFFFF) << 12) | ((rd & 0x1F) << 7) | (opcode & 0x7F)


def enc_i(opcode: int, funct3: int, rd: int, rs1: int, imm12: int) -> int:
    return ((imm12 & 0xFFF) << 20) | ((rs1 & 0x1F) << 15) | ((funct3 & 7) << 12) | ((rd & 0x1F) << 7) | (opcode & 0x7F)


def enc_s(funct3: int, rs1: int, rs2: int, imm12: int) -> int:
    uimm = imm12 & 0xFFF
    return (((uimm >> 5) & 0x7F) << 25) | ((rs2 & 0x1F) << 20) | ((rs1 & 0x1F) << 15) | ((funct3 & 7) << 12) | ((uimm & 0x1F) << 7) | 0x23


def enc_b(funct3: int, rs1: int, rs2: int, pc: int, target: int) -> int:
    imm = target - pc
    if imm % 2 != 0 or not (-4096 <= imm < 4096):
        raise ValueError(f"Branch offset out of range: pc=0x{pc:08x} target=0x{target:08x}")
    u = imm & 0x1FFF
    return (
        (((u >> 12) & 1) << 31)
        | (((u >> 5) & 0x3F) << 25)
        | ((rs2 & 0x1F) << 20)
        | ((rs1 & 0x1F) << 15)
        | ((funct3 & 7) << 12)
        | (((u >> 1) & 0xF) << 8)
        | (((u >> 11) & 1) << 7)
        | 0x63
    )


def enc_j(rd: int, pc: int, target: int) -> int:
    imm = target - pc
    if imm % 2 != 0 or not (-(1 << 20) <= imm < (1 << 20)):
        raise ValueError(f"JAL offset out of range: pc=0x{pc:08x} target=0x{target:08x}")
    u = imm & 0x1FFFFF
    return (
        (((u >> 20) & 1) << 31)
        | (((u >> 1) & 0x3FF) << 21)
        | (((u >> 11) & 1) << 20)
        | (((u >> 12) & 0xFF) << 12)
        | ((rd & 0x1F) << 7)
        | 0x6F
    )


def decode_rv32i(w: int, pc: int) -> str:
    op = w & 0x7F
    rd = (w >> 7) & 0x1F
    f3 = (w >> 12) & 7
    rs1 = (w >> 15) & 0x1F
    rs2 = (w >> 20) & 0x1F
    if w == 0x0FF0000F:
        return "fence iorw, iorw"
    if op == 0x37:
        return f"lui {REGS[rd]}, 0x{(w >> 12) & 0xFFFFF:x}"
    if op == 0x17:
        imm = sext(w >> 12, 20) << 12
        return f"auipc {REGS[rd]}, 0x{(w >> 12) & 0xFFFFF:x} ; 0x{(pc + imm) & 0xFFFFFFFF:08x}"
    if op == 0x13 and f3 == 0:
        return f"addi {REGS[rd]}, {REGS[rs1]}, {sext(w >> 20, 12)}"
    if op == 0x03 and f3 == 2:
        return f"lw {REGS[rd]}, {sext(w >> 20, 12)}({REGS[rs1]})"
    if op == 0x23 and f3 == 2:
        imm = sext((((w >> 25) & 0x7F) << 5) | ((w >> 7) & 0x1F), 12)
        return f"sw {REGS[rs2]}, {imm}({REGS[rs1]})"
    if op == 0x63:
        imm = sext((((w >> 31) & 1) << 12) | (((w >> 7) & 1) << 11) | (((w >> 25) & 0x3F) << 5) | (((w >> 8) & 0xF) << 1), 13)
        mn = {0: "beq", 1: "bne", 6: "bltu", 7: "bgeu"}.get(f3, f"b{f3}")
        return f"{mn} {REGS[rs1]}, {REGS[rs2]}, 0x{pc + imm:08x}"
    if op == 0x6F:
        imm = sext((((w >> 31) & 1) << 20) | (((w >> 12) & 0xFF) << 12) | (((w >> 20) & 1) << 11) | (((w >> 21) & 0x3FF) << 1), 21)
        return f"jal {REGS[rd]}, 0x{pc + imm:08x}"
    if op == 0x67 and f3 == 0:
        return f"jalr {REGS[rd]}, {sext(w >> 20, 12)}({REGS[rs1]})"
    return f".word 0x{w:08x}"


def build_trampoline() -> bytes:
    # 寄存器索引：zero=0, ra=1, sp=2, t0=5, a0=10, a1=11, a2=12, a3=13
    bad_pkt_idx_vma = TRAMP_VMA + 0x7C
    bad_len_vma = TRAMP_VMA + 0x84
    doorbell_tramp_vma = TRAMP_VMA + 0x8C
    lock_struct_vma = TRAMP_VMA + 0x98
    lock_retry_vma = TRAMP_VMA + 0x30

    words = [
        # +0x00: pkt_idx 越界护栏：拒绝 pkt_idx >= 3000，返回 0 避免上层调用 pkt_free 毒化包池
        enc_u(0x37, 5, 1),                                  # +0x00: lui  t0, 0x1
        enc_i(0x13, 0, 5, 5, PKT_POOL_SIZE - 4096),         # +0x04: addi t0, t0, -1096 (t0 = 3000)
        enc_b(7, 10, 5, TRAMP_VMA + 0x08, bad_pkt_idx_vma), # +0x08: bgeu a0, t0, .bad_pkt_idx
        # +0x0c: 包长护栏：拒绝 len == 0 或 len > 2047（如 16-bit 无符号下溢导致的 0xFFxx 巨帧）
        enc_i(0x13, 0, 5, 0, 2047),                         # +0x0c: addi t0, zero, 2047
        enc_b(6, 5, 11, TRAMP_VMA + 0x10, bad_len_vma),     # +0x10: bltu t0, a1, .bad_len
        enc_b(0, 11, 0, TRAMP_VMA + 0x14, bad_len_vma),     # +0x14: beq  a1, zero, .bad_len
        # +0x18: 保存 ra 与参数 a0..a3
        enc_i(0x13, 0, 2, 2, -32),                          # +0x18: addi sp, sp, -32
        enc_s(2, 2, 1, 28),                                 # +0x1c: sw   ra, 28(sp)
        enc_s(2, 2, 10, 24),                                # +0x20: sw   a0, 24(sp)
        enc_s(2, 2, 11, 20),                                # +0x24: sw   a1, 20(sp)
        enc_s(2, 2, 12, 16),                                # +0x28: sw   a2, 16(sp)
        enc_s(2, 2, 13, 12),                                # +0x2c: sw   a3, 12(sp)
        # +0x30 (.lock_retry): 获取硬件阻塞自旋锁 (hw_lock 返回 0 成功, -1 重试)
        enc_u(0x17, 10, 0),                                 # +0x30: auipc a0, 0
        enc_i(0x13, 0, 10, 10, lock_struct_vma - (TRAMP_VMA + 0x30)),  # +0x34: addi a0, a0, 104
        enc_j(1, TRAMP_VMA + 0x38, HW_LOCK_VMA),            # +0x38: jal  ra, hw_lock
        enc_b(1, 10, 0, TRAMP_VMA + 0x3C, lock_retry_vma),  # +0x3c: bne  a0, zero, .lock_retry
        # +0x40: acquire 全屏障，确保临界区内对环索引与描述符的读写不会重排到持锁之前
        0x0FF0000F,                                         # +0x40: fence iorw, iorw
        # +0x44: 恢复参数并调用原版 tdma_tx_enq
        enc_i(0x03, 2, 10, 2, 24),                          # +0x44: lw   a0, 24(sp)
        enc_i(0x03, 2, 11, 2, 20),                          # +0x48: lw   a1, 20(sp)
        enc_i(0x03, 2, 12, 2, 16),                          # +0x4c: lw   a2, 16(sp)
        enc_i(0x03, 2, 13, 2, 12),                          # +0x50: lw   a3, 12(sp)
        enc_j(1, TRAMP_VMA + 0x54, TDMA_TX_ENQ_VMA),        # +0x54: jal  ra, tdma_tx_enq
        0x0FF0000F,                                         # +0x58: fence iorw, iorw
        enc_s(2, 2, 10, 24),                                # +0x5c: sw   a0, 24(sp) (暂存返回值)
        # +0x60: 释放硬件自旋锁
        enc_u(0x17, 10, 0),                                 # +0x60: auipc a0, 0
        enc_i(0x13, 0, 10, 10, lock_struct_vma - (TRAMP_VMA + 0x60)),  # +0x64: addi a0, a0, 56
        enc_j(1, TRAMP_VMA + 0x68, HW_UNLOCK_VMA),          # +0x68: jal  ra, hw_unlock
        # +0x6c: 恢复返回值与栈并返回
        enc_i(0x03, 2, 10, 2, 24),                          # +0x6c: lw   a0, 24(sp)
        enc_i(0x03, 2, 1, 2, 28),                           # +0x70: lw   ra, 28(sp)
        enc_i(0x13, 0, 2, 2, 32),                           # +0x74: addi sp, sp, 32
        enc_i(0x67, 0, 0, 1, 0),                            # +0x78: ret
        # +0x7c (.bad_pkt_idx): 非法 pkt_idx 快速失败，返回 0 跳过 pkt_free
        enc_i(0x13, 0, 10, 0, 0),                           # +0x7c: addi a0, zero, 0
        enc_i(0x67, 0, 0, 1, 0),                            # +0x80: ret
        # +0x84 (.bad_len): 非法包长快速失败，返回 -1 由上层释放 pkt_idx
        enc_i(0x13, 0, 10, 0, -1),                          # +0x84: addi a0, zero, -1
        enc_i(0x67, 0, 0, 1, 0),                            # +0x88: ret
        # +0x8c (.doorbell_fence): 写描述符与写 TDMA1_CTX 门铃间的跨总线全屏障
        0x0FF0000F,                                         # +0x8c: fence iorw, iorw
        ORIG_DOORBELL_INSN,                                 # +0x90: lui  a4, 0x1fb51
        enc_j(0, doorbell_tramp_vma + 0x08, DOORBELL_RET_VMA),  # +0x94: j 0x8400a8ea
        # +0x98: 锁结构体 { u32 lock_id = 10; u32 reserved = 0; }
        LOCK_ID,                                            # +0x98: .word 10
        0,                                                  # +0x9c: .word 0
    ]
    assert len(words) == 40
    return struct.pack("<40I", *words)


def verify_patched(img: bytes) -> None:
    expected_len = TRAMP_OFF + 0xA0
    assert len(img) == expected_len, f"unexpected output size {len(img)}"
    patch_call = struct.unpack_from("<I", img, CALL_SITE_OFF)[0]
    assert decode_rv32i(patch_call, VMA_BASE + CALL_SITE_OFF) == f"jal ra, 0x{TRAMP_VMA:08x}", \
        f"unexpected call insn at 0x84005bfa: 0x{patch_call:08x}"
    doorbell_call = struct.unpack_from("<I", img, DOORBELL_SITE_OFF)[0]
    assert decode_rv32i(doorbell_call, VMA_BASE + DOORBELL_SITE_OFF) == f"jal zero, 0x{DOORBELL_TRAMP_VMA:08x}", \
        f"unexpected doorbell jump insn at 0x8400a8e6: 0x{doorbell_call:08x}"
    actual_guard = img[TDMA_LEN_GUARD_OFF:TDMA_LEN_GUARD_OFF + len(TDMA_LEN_GUARD_REP)]
    assert actual_guard == TDMA_LEN_GUARD_REP, \
        f"tdma length guard mismatch at 0x{TDMA_LEN_GUARD_OFF:x}: got {actual_guard.hex()}, want {TDMA_LEN_GUARD_REP.hex()}"

    bad_pkt_idx_vma = TRAMP_VMA + 0x7C
    bad_len_vma = TRAMP_VMA + 0x84
    lock_retry_vma = TRAMP_VMA + 0x30
    tramp_words = struct.unpack_from("<40I", img, TRAMP_OFF)
    expected_disasm = {
        0: "lui t0, 0x1",
        1: "addi t0, t0, -1096",
        2: f"bgeu a0, t0, 0x{bad_pkt_idx_vma:08x}",
        3: "addi t0, zero, 2047",
        4: f"bltu t0, a1, 0x{bad_len_vma:08x}",
        5: f"beq a1, zero, 0x{bad_len_vma:08x}",
        12: f"auipc a0, 0x0 ; 0x{lock_retry_vma:08x}",
        13: "addi a0, a0, 104",
        14: f"jal ra, 0x{HW_LOCK_VMA:08x}",
        15: f"bne a0, zero, 0x{lock_retry_vma:08x}",
        16: "fence iorw, iorw",
        21: f"jal ra, 0x{TDMA_TX_ENQ_VMA:08x}",
        22: "fence iorw, iorw",
        24: f"auipc a0, 0x0 ; 0x{TRAMP_VMA + 0x60:08x}",
        25: "addi a0, a0, 56",
        26: f"jal ra, 0x{HW_UNLOCK_VMA:08x}",
        30: "jalr zero, 0(ra)",
        31: "addi a0, zero, 0",
        32: "jalr zero, 0(ra)",
        33: "addi a0, zero, -1",
        34: "jalr zero, 0(ra)",
        35: "fence iorw, iorw",
        36: "lui a4, 0x1fb51",
        37: f"jal zero, 0x{DOORBELL_RET_VMA:08x}",
        38: ".word 0x0000000a",
        39: ".word 0x00000000",
    }
    print(f"Patch site 0x{VMA_BASE + CALL_SITE_OFF:08x}: 0x{patch_call:08x}  {decode_rv32i(patch_call, VMA_BASE + CALL_SITE_OFF)}")
    print(f"Patch site 0x{VMA_BASE + DOORBELL_SITE_OFF:08x}: 0x{doorbell_call:08x}  {decode_rv32i(doorbell_call, VMA_BASE + DOORBELL_SITE_OFF)}")
    print(f"TDMA length guard OK at 0x{TDMA_LEN_GUARD_OFF:x} ({len(TDMA_LEN_GUARD_REP)} bytes)")
    for idx, w in enumerate(tramp_words):
        pc = TRAMP_VMA + idx * 4
        txt = decode_rv32i(w, pc) if idx < 38 else f".word 0x{w:08x}"
        if idx in expected_disasm:
            assert txt == expected_disasm[idx], f"mismatch at +{idx*4:#x}: got {txt!r}, want {expected_disasm[idx]!r}"
        print(f"  0x{pc:08x}: 0x{w:08x}  {txt}")
    assert tramp_words[0] == 0x000012B7, f"expected 0x000012b7 at +0x00, got 0x{tramp_words[0]:08x}"
    assert tramp_words[1] == 0xBB828293, f"expected 0xbb828293 at +0x04, got 0x{tramp_words[1]:08x}"
    assert tramp_words[16] == 0x0FF0000F, f"expected 0x0ff0000f at +0x40, got 0x{tramp_words[16]:08x}"
    assert tramp_words[35] == 0x0FF0000F, f"expected 0x0ff0000f at +0x8c, got 0x{tramp_words[35]:08x}"
    assert tramp_words[36] == ORIG_DOORBELL_INSN, f"expected 0x{ORIG_DOORBELL_INSN:08x} at +0x90, got 0x{tramp_words[36]:08x}"
    assert tramp_words[38] == LOCK_ID
    for off, _orig, rep in PIPELINE_REPLACEMENTS:
        actual = img[off:off + len(rep)]
        assert actual == rep, f"pipeline order mismatch at 0x{off:x}: got {actual.hex()}, want {rep.hex()}"
        print(f"Pipeline order OK at 0x{off:x} ({len(rep)} bytes)")


def patch_firmware(src_path: pathlib.Path, dst_path: pathlib.Path) -> None:
    raw = src_path.read_bytes()
    if len(raw) != ORIG_SIZE:
        raise SystemExit(f"错误: 输入固件大小 {len(raw)} != {ORIG_SIZE}，请传入未打补丁的原版 98K 固件")
    cur_insn = struct.unpack_from("<I", raw, CALL_SITE_OFF)[0]
    if cur_insn != ORIG_CALL_INSN:
        raise SystemExit(f"错误: 0x84005bfa 原始指令 0x{cur_insn:08x} != 0x{ORIG_CALL_INSN:08x}")
    cur_db = struct.unpack_from("<I", raw, DOORBELL_SITE_OFF)[0]
    if cur_db != ORIG_DOORBELL_INSN:
        raise SystemExit(f"错误: 0x8400a8e6 原始指令 0x{cur_db:08x} != 0x{ORIG_DOORBELL_INSN:08x}")

    buf = bytearray(raw)
    if buf[TDMA_LEN_GUARD_OFF:TDMA_LEN_GUARD_OFF + len(TDMA_LEN_GUARD_ORIG)] != TDMA_LEN_GUARD_ORIG:
        raise SystemExit(f"错误: 0x{TDMA_LEN_GUARD_OFF:x} 处 TDMA 包长计算指令与原版固件不符")
    buf[TDMA_LEN_GUARD_OFF:TDMA_LEN_GUARD_OFF + len(TDMA_LEN_GUARD_ORIG)] = TDMA_LEN_GUARD_REP
    for off, orig, rep in PIPELINE_REPLACEMENTS:
        if buf[off:off + len(orig)] != orig:
            raise SystemExit(f"错误: 0x{off:x} 处双核交接指令与原版固件不符")
        buf[off:off + len(orig)] = rep
    buf.extend(b"\x00" * (TRAMP_OFF - len(buf)))
    struct.pack_into("<I", buf, CALL_SITE_OFF, enc_j(1, VMA_BASE + CALL_SITE_OFF, TRAMP_VMA))
    struct.pack_into("<I", buf, DOORBELL_SITE_OFF, enc_j(0, VMA_BASE + DOORBELL_SITE_OFF, DOORBELL_TRAMP_VMA))
    buf.extend(build_trampoline())

    out = bytes(buf)
    verify_patched(out)
    dst_path.write_bytes(out)
    sha256 = hashlib.sha256(out).hexdigest()
    print(f"OK: wrote {dst_path} ({len(out)} bytes, sha256={sha256})")


def main() -> None:
    default_bin = pathlib.Path(__file__).resolve().parent / "files" / "en7581_MT7916_npu_rv32.bin"
    ap = argparse.ArgumentParser(description="Patch 98K Airoha NPU RV32 firmware for TDMA TX mutex & length guard")
    ap.add_argument("-i", "--input", type=pathlib.Path, default=default_bin, help="输入固件路径（原版或 --verify 时的已补丁固件）")
    ap.add_argument("-o", "--output", type=pathlib.Path, help="输出已补丁固件路径")
    ap.add_argument("--verify", action="store_true", help="仅对输入文件执行反汇编与字节完整性校验")
    args = ap.parse_args()
    if args.verify:
        data = args.input.read_bytes()
        verify_patched(data)
        sha256 = hashlib.sha256(data).hexdigest()
        print(f"VERIFY OK: {args.input} ({len(data)} bytes, sha256={sha256})")
        return
    if not args.output:
        ap.error("未指定 --verify 时必须提供 -o/--output")
    patch_firmware(args.input, args.output)


if __name__ == "__main__":
    main()
