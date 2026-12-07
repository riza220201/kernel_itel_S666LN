#!/usr/bin/env python3
"""
patch-lts-camera.py <rs4-5.10-imgsensor_isp6s.ko> <lts-imgsensor_isp6s.ko> <out-imgsensor_isp6s.ko>

Symbol-addressed graft of itel RS4 (S666LN) 5.10 camera subdrivers
(HI5022Q_MIPI_RAW + GC08A8_MIPI_RAW) into our source-built 6.12-lts
imgsensor_isp6s.ko containing rs4_imgsensor_project.c host slots.
"""
import struct
import sys
import elftools.elf.elffile as ef

RS4_TEXT_START = 0x126D0
RS4_TEXT_END = 0x1A2CC
RS4_TEXT_LEN = RS4_TEXT_END - RS4_TEXT_START  # 0x7bfc
RS4_BSS_START = 0xFBC0
RS4_BSS_END = 0x17C10

R_AARCH64_JUMP26 = 282
R_AARCH64_CALL26 = 283


def encode_b(pc, target, is_bl=False):
    diff = target - pc
    assert diff % 4 == 0, f"unaligned branch {hex(pc)} -> {hex(target)}"
    imm26 = (diff >> 2) & 0x3FFFFFF
    return (0x94000000 if is_bl else 0x14000000) | imm26


def build_i2c_wrap(wrap_pc, get_dev_pc, target_pc):
    words = [
        0xD503233F,  # paciasp
        0xA9BC7BFD,  # stp x29, x30, [sp, #-0x40]!
        0xA9010BE1,  # stp x1, x2, [sp, #0x10]
        0xA90213E3,  # stp x3, x4, [sp, #0x20]
        0xA9031BE5,  # stp x5, x6, [sp, #0x30]
        encode_b(wrap_pc + 0x14, get_dev_pc, is_bl=True),
        0xA9410BE1,  # ldp x1, x2, [sp, #0x10]
        0xA94213E3,  # ldp x3, x4, [sp, #0x20]
        0xA9431BE5,  # ldp x5, x6, [sp, #0x30]
        0xA8C47BFD,  # ldp x29, x30, [sp], #0x40
        0xD50323BF,  # autiasp
        0xB4000040,  # cbz x0, +8
        encode_b(wrap_pc + 0x30, target_pc, is_bl=False),
        0x12800000,  # mov w0, #-1
        0xD65F03C0,  # ret
    ]
    return struct.pack("<15I", *words)


def main():
    if len(sys.argv) != 4:
        sys.exit(f"usage: {sys.argv[0]} <rs4-510.ko> <lts-in.ko> <lts-out.ko>")
    rs4_ko, lts_in, lts_out = sys.argv[1], sys.argv[2], sys.argv[3]

    with open(lts_in, "rb") as f612:
        b612 = bytearray(f612.read())

    with open(rs4_ko, "rb") as f510, open(lts_in, "rb") as f612:
        e510 = ef.ELFFile(f510)
        e612 = ef.ELFFile(f612)

        sym510 = list(e510.get_section_by_name(".symtab").iter_symbols())
        sym612 = list(e612.get_section_by_name(".symtab").iter_symbols())

        sym612_by_name = {}
        for i, s in enumerate(sym612):
            if s.name:
                # Prefer GLOBAL/UNDEF over LOCAL if duplicated
                if s.name not in sym612_by_name or s["st_info"]["bind"] != "STB_LOCAL":
                    sym612_by_name[s.name] = i

        sec612_sym_idx = {}
        for i, s in enumerate(sym612):
            if s["st_info"]["type"] == "STT_SECTION":
                sec612_sym_idx[e612.get_section(s["st_shndx"]).name] = i

        sec510_text = e510.get_section_by_name(".text")
        sec510_rodata = e510.get_section_by_name(".rodata")
        sec510_data = e510.get_section_by_name(".data")

        sec612_text = e612.get_section_by_name(".text")
        sec612_data = e612.get_section_by_name(".data")
        sec612_bss = e612.get_section_by_name(".bss")
        sec612_rela_text = e612.get_section_by_name(".rela.text")

        # Locate host slots by symbol name
        graft_sym = sym612[sym612_by_name["rs4_sensor_graft_area"]]
        ro_sym = sym612[sym612_by_name["rs4_sensor_rodata_slot"]]
        da_sym = sym612[sym612_by_name["rs4_sensor_data_slot"]]
        gd_sym = sym612[sym612_by_name["rs4_sensor_guard_slot"]]
        bs_sym = sym612[sym612_by_name["rs4_sensor_bss_slot"]]

        assert e612.get_section(graft_sym["st_shndx"]).name == ".text"
        assert e612.get_section(ro_sym["st_shndx"]).name == ".data"
        assert e612.get_section(da_sym["st_shndx"]).name == ".data"
        assert e612.get_section(gd_sym["st_shndx"]).name == ".data"
        assert e612.get_section(bs_sym["st_shndx"]).name == ".bss"

        graft_start = graft_sym["st_value"]
        graft_end = graft_start + graft_sym["st_size"]
        base_text = (graft_start + 16) & ~0xF
        wrap_read_pc = base_text + RS4_TEXT_LEN
        wrap_write_pc = wrap_read_pc + 0x3C
        assert wrap_write_pc + 0x3C <= graft_end, f"graft area too small: {hex(wrap_write_pc+0x3c)} > {hex(graft_end)}"

        base_rodata = ro_sym["st_value"]
        base_data = da_sym["st_value"]
        base_guard = gd_sym["st_value"]
        base_bss = bs_sym["st_value"]

        ro510_bytes = sec510_rodata.data()
        da510_bytes = sec510_data.data()
        assert len(ro510_bytes) <= ro_sym["st_size"]
        assert len(da510_bytes) <= da_sym["st_size"]
        assert (RS4_BSS_END - RS4_BSS_START) <= bs_sym["st_size"]

        # 1. Transform RS4 5.10 .text slice [0x126d0..0x1a2cc]
        tx_slice = bytearray(sec510_text.data()[RS4_TEXT_START:RS4_TEXT_END])
        for pos in range(0, len(tx_slice), 4):
            w = struct.unpack_from("<I", tx_slice, pos)[0]
            if w in (0xF800865E, 0xF85F8E5E):  # SCS push/pop -> nop
                struct.pack_into("<I", tx_slice, pos, 0xD503201F)

        # Patch check_hi5022q_otp kmalloc call at 0x1556c..0x15574 -> __kmalloc_noprof(0x1482, GFP_KERNEL)
        struct.pack_into("<I", tx_slice, 0x1556C - RS4_TEXT_START, 0x52829040)  # mov w0, #0x1482
        struct.pack_into("<I", tx_slice, 0x15570 - RS4_TEXT_START, 0xD503201F)  # nop

        get_dev_pc = sym612[sym612_by_name["imgsensor_i2c_get_device"]]["st_value"]
        i2c_read_pc = sym612[sym612_by_name["imgsensor_i2c_read"]]["st_value"]
        i2c_write_pc = sym612[sym612_by_name["imgsensor_i2c_write"]]["st_value"]
        tx_slice.extend(build_i2c_wrap(wrap_read_pc, get_dev_pc, i2c_read_pc))
        tx_slice.extend(build_i2c_wrap(wrap_write_pc, get_dev_pc, i2c_write_pc))

        tx612_file_off = sec612_text["sh_offset"]
        # Fill entire graft_sym range with NOPs first, then write tx_slice at base_text
        for pos in range(graft_start, graft_end, 4):
            struct.pack_into("<I", b612, tx612_file_off + pos, 0xD503201F)
        b612[tx612_file_off + base_text : tx612_file_off + base_text + len(tx_slice)] = tx_slice

        # 2. Copy RS4 5.10 .rodata and .data into dedicated .data slots
        da612_file_off = sec612_data["sh_offset"]
        b612[da612_file_off + base_rodata : da612_file_off + base_rodata + len(ro510_bytes)] = ro510_bytes
        b612[da612_file_off + base_data : da612_file_off + base_data + len(da510_bytes)] = da510_bytes
        struct.pack_into("<Q", b612, da612_file_off + base_guard, 0xDEADBEEFCAFEBABE)

        # 3. Wire the 13 noinline C trampoline stubs to the grafted RS4 5.10 entry points
        tramps = [
            ("rs4_tramp_hi5022q_open",            0x126F4),
            ("rs4_tramp_hi5022q_get_info",        0x12DA8),
            ("rs4_tramp_hi5022q_get_resolution",  0x12E60),
            ("rs4_tramp_hi5022q_feature_control", 0x12EBC),
            ("rs4_tramp_hi5022q_control",         0x140A8),
            ("rs4_tramp_hi5022q_close",           0x14CFC),
            ("rs4_tramp_gc08a8_read_region",      0x17BC0),
            ("rs4_tramp_gc08a8_open",             0x17D6C),
            ("rs4_tramp_gc08a8_get_info",         0x17FDC),
            ("rs4_tramp_gc08a8_get_resolution",   0x18084),
            ("rs4_tramp_gc08a8_feature_control",  0x180C4),
            ("rs4_tramp_gc08a8_control",          0x19838),
            ("rs4_tramp_gc08a8_close",            0x19CEC),
        ]

        sym_text_612 = sec612_sym_idx[".text"]
        sym_data_612 = sec612_sym_idx[".data"]
        sym_bss_612 = sec612_sym_idx[".bss"]

        tramp_ranges = []
        tramp_relas = []
        for tname, rs4_dst in tramps:
            ts = sym612[sym612_by_name[tname]]
            t_pc = ts["st_value"]
            t_sz = ts["st_size"]
            assert t_sz >= 8, f"{tname} size {t_sz} < 8"
            dst_pc = base_text + (rs4_dst - RS4_TEXT_START)
            b_insn = encode_b(t_pc + 4, dst_pc)
            struct.pack_into("<II", b612, tx612_file_off + t_pc, 0xD503245F, b_insn)  # bti c; b dst_pc
            tramp_ranges.append((t_pc, t_pc + t_sz))
            tramp_relas.append((t_pc + 4, sym_text_612, R_AARCH64_JUMP26, dst_pc))

        # 4. Translate RS4 5.10 .rela.text relocations
        rel510 = {s["sh_info"]: s for s in e510.iter_sections() if s["sh_type"] in ("SHT_RELA", "SHT_REL")}
        rt510 = rel510[e510.get_section_index(".text")]

        new_relas = list(tramp_relas)
        for r in rt510.iter_relocations():
            off510 = r["r_offset"]
            if not ((0x126D0 <= off510 < 0x158A4) or (0x17BC0 <= off510 < 0x1A2CC)):
                continue
            if off510 in (0x1556C, 0x15570):
                continue

            new_off = base_text + (off510 - RS4_TEXT_START)
            rtype = r["r_info_type"]
            rs = sym510[r["r_info_sym"]]
            sh = rs["st_shndx"]

            if sh == "SHN_UNDEF":
                name = rs.name
                if name == "printk":
                    name = "_printk"
                elif name == "kmem_cache_alloc_trace":
                    name = "__kmalloc_noprof"
                if name == "__stack_chk_guard":
                    new_sym = sym_data_612
                    new_add = base_guard + r["r_addend"]
                else:
                    if name not in sym612_by_name:
                        raise RuntimeError(f"Missing SHN_UNDEF symbol {name!r} in LTS imgsensor_isp6s.ko")
                    new_sym = sym612_by_name[name]
                    new_add = r["r_addend"]
            else:
                if rs.name == "pgi2c_cfg_legacy":
                    new_sym = sym_data_612
                    new_add = base_guard + r["r_addend"]
                elif rs.name == "imgsensor_i2c_read":
                    new_sym = sym_text_612
                    new_add = wrap_read_pc
                elif rs.name == "imgsensor_i2c_write":
                    new_sym = sym_text_612
                    new_add = wrap_write_pc
                else:
                    secname = e510.get_section(sh).name
                    target_off = rs["st_value"] + r["r_addend"]
                    if secname == ".text":
                        assert RS4_TEXT_START <= target_off < RS4_TEXT_END
                        new_sym = sym_text_612
                        new_add = base_text + (target_off - RS4_TEXT_START)
                    elif secname == ".rodata":
                        new_sym = sym_data_612
                        new_add = base_rodata + target_off
                    elif secname == ".data":
                        new_sym = sym_data_612
                        new_add = base_data + target_off
                    elif secname == ".bss":
                        assert RS4_BSS_START <= target_off < RS4_BSS_END
                        new_sym = sym_bss_612
                        new_add = base_bss + (target_off - RS4_BSS_START)
                    else:
                        raise RuntimeError(f"Unexpected section {secname}")

            new_relas.append((new_off, new_sym, rtype, new_add))

        new_relas.append((wrap_read_pc + 0x14, sym612_by_name["imgsensor_i2c_get_device"], R_AARCH64_CALL26, 0))
        new_relas.append((wrap_read_pc + 0x30, sym612_by_name["imgsensor_i2c_read"], R_AARCH64_JUMP26, 0))
        new_relas.append((wrap_write_pc + 0x14, sym612_by_name["imgsensor_i2c_get_device"], R_AARCH64_CALL26, 0))
        new_relas.append((wrap_write_pc + 0x30, sym612_by_name["imgsensor_i2c_write"], R_AARCH64_JUMP26, 0))

        # 5. Collect pre-allocated .rela.text slots inside graft_sym and tramp_ranges
        rt612_off = sec612_rela_text["sh_offset"]
        rt612_num = sec612_rela_text.num_relocations()
        avail_slots = []
        for idx in range(rt612_num):
            ent_off = rt612_off + idx * 24
            r_offset, r_info, r_addend = struct.unpack_from("<QQq", b612, ent_off)
            in_graft = graft_start <= r_offset < graft_end
            in_tramp = any(lo <= r_offset < hi for lo, hi in tramp_ranges)
            if in_graft or in_tramp:
                avail_slots.append(ent_off)

        print(f"patch-lts-camera: relas needed={len(new_relas)}, pre-allocated slots={len(avail_slots)}")
        assert len(avail_slots) >= len(new_relas), f"Need {len(new_relas)} slots, have {len(avail_slots)}"

        for i, ent_off in enumerate(avail_slots):
            if i < len(new_relas):
                roff, rsym, rtype, radd = new_relas[i]
                rinfo = (rsym << 32) | (rtype & 0xFFFFFFFF)
                struct.pack_into("<QQq", b612, ent_off, roff, rinfo, radd)
            else:
                struct.pack_into("<QQq", b612, ent_off, 0, 0, 0)

    with open(lts_out, "wb") as out:
        out.write(b612)
    print(f"patch-lts-camera: wrote {lts_out} ({len(b612)} bytes)")


if __name__ == "__main__":
    main()
