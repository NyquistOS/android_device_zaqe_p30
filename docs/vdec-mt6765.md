# MT6765 video decoder (VDEC): reverse-engineering notes

Status: working notes for the open V4L2 stateless decoder. Nothing here comes
from MediaTek documentation. Everything was derived from:

- the GPL kernel sources of the stock BSP (`videocodec` misc driver, device
  tree);
- disassembly and decompilation of the stock userspace driver
  `vendor/lib64/libvcodecdrv.so` (arm64, sha256 `aeb5b1900998a016...`) and
  `libvcodec_utility.so` (sha256 `a692519bb84e92d6...`);
- comparison with the upstream `mtk-vcodec` driver, which drives the same IP
  family on MT8173/MT8183.

Driver design and work plan: [vdec-mt6765-driver-plan.md](vdec-mt6765-driver-plan.md).

## Conventions

- **[C]** means *confirmed*. The value or sequence was read directly from code.
  The reference is given as `function@address`; addresses are virtual addresses
  inside `libvcodecdrv.so` with an image base of 0. For example,
  `H264_HAL_DecStart@0x6ea70`. Kernel references give the file name.
- **[I]** means *inferred*. It is derived from naming, data flow, sizes or
  analogy with MT8173. It must be checked with a register trace or on
  hardware.
- **[H]** means *measured on hardware*, on a P30 running the upstream driver.
- **[?]** means *unknown*. It needs a trace; see the trace plan at the end.
- Register offsets are relative to the block base given in the block table.
  `X[0xNN]` means the 32-bit register at offset `0xNN` in block `X`.

## 1. Stock software architecture

| Layer | Component | Notes |
|---|---|---|
| Codec2 HAL | `libcodec2_mtk_vdec.so`, `c2.mtk.*.decoder` | `mtk_platform_codecs_config.xml` sets `driverIntf="proprietary"` for every codec. |
| Codec driver | `libvcodecdrv.so` | `eVDecDrvCreate` chooses a per-codec ops table (`gH264_DRV_IF`, `gH265_DRV_IF`, `gMPEG4_DRV_IF`, `gMPEG2_DRV_IF`, `gVC1_DRV_IF`, `gVP8_DRV_IF`, `gVP9_DRV_IF`, plus the secure variants). It parses the bitstream and **programs the VDEC registers directly from userspace**. |
| HW access | `libvcodec_utility.so` | Opens `/dev/Vcodec`, uses `mmap` to map register pages (`eHalGetMMAP`), and issues ioctls for HW lock, IRQ wait, buffer IOVA and cache maintenance. |
| Kernel | `videocodec` misc driver (`drivers/misc/mediatek/videocodec/v1`) | Handles power, clocks, the HW lock, the IRQ, and dma-buf to IOVA. It contains no codec logic. |

Points that correct earlier assumptions in `BLOBS.md`:

- **There is no VCU/VPU/SCP firmware on MT6765.** No `vpud` daemon runs and no
  microcontroller is involved. The CPU programs every register.
- The `lib*dec*.ca7.so` libraries (`libh264dec_*`, `libhevce_*`, `libvp9dec_*`,
  ...) are ARM software decoders used for fallback and for VP8/VP9. They do not
  touch the hardware. `libvp8dec_sa.ca7.so` has hooks for hardware deblocking
  (`VP8DECHWDB*`), but the stock kernel refuses a VP8 HW lock, so they are not
  used.
- `media_codecs_c2.xml` [C]:

  | Codec | Hardware | Limits |
  |---|---|---|
  | AVC | yes | up to 3840x2160, performance point 1080p30 |
  | HEVC | yes | up to 3840x2160, performance point 1080p30 |
  | MPEG-4, MPEG-2 | yes | 2048x1088 |
  | H.263 | yes | 1408x1152 |
  | VC-1 | yes | 1920x1088 |
  | VP8, VP9 | no, `software-codec` | |

### 1.1 Kernel interface used by the blobs (`/dev/Vcodec`)

These values come from `include/videocodec_kernel_driver.h` and
`v1/videocodec_kernel_drv*.c` in the modules repo [C]. The ioctl magic is `'M'`.

| ioctl | nr | Use in libvcodec_utility |
|---|---|---|
| `VCODEC_WAITISR` | `_IOW 0x0b` | `WaitISR`. Blocks until the decoder IRQ arrives or the timeout expires. The IRQ status is **not** returned. |
| `VCODEC_LOCKHW` | `_IOW 0x0d` | `eVideoLockHW`. Takes the shared codec lock and sets up GCON (see §2.2). |
| `VCODEC_INITHWLOCK` / `DEINITHWLOCK` | `0x20` / `0x21` | Per-instance setup and teardown. |
| `VCODEC_ALLOC_NON_CACHE_BUFFER` / `FREE` | `0x22` / `0x23` | `eVideoMemAlloc`. |
| `VCODEC_SET_THREAD_ID` | `0x24` | |
| `VCODEC_INC_PWR_USER` / `DEC_PWR_USER` | `0x27` / `0x28` | `eValInit` / `eValDeInit`. |
| `VCODEC_GET_CPU_LOADING_INFO` | `0x29` | |
| `VCODEC_GET_CORE_LOADING` / `GET_CORE_NUMBER` | `0x30` / `0x31` | |
| `VCODEC_SET_CPU_OPP_LIMIT` | `0x32` | |
| `VCODEC_UNLOCKHW` | `0x33` | |
| `VCODEC_MB` | `0x34` | Memory barrier. `eHalCmdProc` issues it after each register batch. |
| `VCODEC_SET_LOG_COUNT` | `0x35` | |
| `VCODEC_SET_FRAME_INFO` | `0x37` | DVFS hint. |
| `VCODEC_MVA_ALLOCATION` / `MVA_FREE` | `_IOWR 0x38` / `0x39` | dma-buf fd to device IOVA (`mtk_vcodec_get_buffer`). |
| `VCODEC_CACHE_FLUSH_BUFF` / `INVALIDATE_BUFF` | `0x40` / `0x41` | |
| `VCODEC_GET_SECURE_HANDLE` | `0x43` | Used by the secure path only. |

`mmap` on `/dev/Vcodec` allows one non-cached `PAGE_SIZE` window per call, and
only inside `0x17000000-0x1704ffff` (VDEC) or the VENC window [C,
`videocodec_kernel_drv.c`].

`eHalGetMMAP` (libvcodec_utility) turns each physical block address into a
mapping [C].

## 2. Hardware blocks

### 2.1 Address map

All blocks sit in the VCODEC subsystem, which VDEC shares with VENC and JPGENC.

| Block (our name) | Physical | Size | Source |
|---|---|---|---|
| GCON / VCODECSYS (clock gates, codec select) | `0x17000000` | 0x1000 | DT `vcodecsys`, `venc_gcon` [C] |
| SMI larb1 | `0x17010000` | | DT [C] |
| VENC | `0x17020000` | | DT, IRQ SPI 230 [C] |
| JPGENC | `0x17030000` | | DT, IRQ SPI 232 [C] |
| **VDEC** | `0x17040000` | 0x10000 | DT `vdec@17040000`, **IRQ SPI 233, active low** [H] |
| VLD (common bitstream engine, MPEG VLD) | `0x17040000` | 0x800 | `Vdec_Drv_H264_open` `eHalGetMMAP` [C] |
| VLD_TOP | `0x17040800` | 0x800 | same [C] |
| MC (motion compensation, frame buffer addresses) | `0x17041000` | 0x1000 | same [C] |
| AVC_VLD (H.264 entropy decoder and slice engine) | `0x17042000` | 0x1000 | same [C] |
| AVC_MV (co-located MV, POC lists) | `0x17043000` | 0x1000 | same [C]. HEVC also uses it. |
| PP (post-processing, deblocking, output write) | `0x17044000` | 0x1000 | same [C] |
| MISC (IRQ, reset, system select, guards) | `0x17045000` | 0x1000 | same, and kernel `VDEC_MISC = VDEC + 0x5000` [C] |
| HEVC_VLD | `0x17048000` | 0x1000 | `Vdec_Drv_H265_open` [C] |
| MBIST | `0x17050000` | | DT. The kernel writes `0x93CEB` at power-on [C]. |

Related IP: the upstream MT8173 binding uses the same set of blocks (LD, TOP,
CM, AD, AV, PP, MISC) in the same relative order, starting at `0x16021000` [C,
`mediatek,vcodec-decoder.yaml`]. The MISC registers we see also match what
upstream `vdec_vp8_if.c` uses on MT8173 [C]:

- `0x84` SYS_SEL
- `0xc8` SPEC_CON
- `0xcc` FUNC_CON
- `0xec` DCM_CON
- `0xf4` SRST
- VLD `0x108` SRST

MT6765 VDEC is therefore the MT8173-generation core. The difference is that the
CPU drives it instead of a VPU.

`mpeg4_hw_reg_init` also keeps base pointers for blocks called "SQT",
"VP8_VLD", "VP6_VLD" and "VP8_VLD2" [C]. Their addresses are supplied by the
caller and were not recovered [?]. VP8 HW blocks may exist but are not used on
stock.

### 2.2 Clocks, power and codec arbitration

**Clock gates.** These live in VCODECSYS at `0x17000000`: `sta 0x0`, `set 0x4`,
`clr 0x8`. They are inverted, so a set bit means the clock is on [C, upstream
`clk-mt6765-vcodec.c`].

| Clock | Bit |
|---|---|
| `CLK_VENC_SET0_LARB` | 0 |
| `CLK_VENC_SET1_VENC` | 4 |
| `CLK_VENC_SET2_JPGENC` | 8 |
| `CLK_VENC_SET3_VDEC` | 12 |

The parent is `mm_ck`. The stock DT gives `venc_gcon` both `CLK_VENC_SET3_VDEC`
("MT_CG_VDEC") and `CLK_VENC_SET1_VENC`.

**Power domain.** `MT6765_POWER_DOMAIN_VCODEC` (value 10 in the modules-repo
header, 7 in the kernel-repo header; check against the scpsys driver in use).
The stock DT also lists `POWER_DOMAIN_DIS` (MM bus) [C, DT].

**DVFS.** The stock driver chooses 228 or 320 MHz through mmdvfs [C,
`videocodec_kernel_drv_plat.c`].

**Codec select.** VDEC, VENC and JPGENC share one memory interface. On
`VCODEC_LOCKHW` for a decoder, the kernel does the following [C,
`videocodec_kernel_drv_plat.c`]:

1. `pm_runtime_get_sync`, then `enable_irq`.
2. Writes `GCON[0x20] = 2` (VCODEC_SEL: 1 = VENC, 2 = VDEC, 4 = JPGENC), and
   repeats the write until the readback matches.
3. Writes `GCON[0x10] = 1`.

On release it does the following [C]:

1. Waits for idle: while `GCON[0]` is non-zero, `VLD[0xf4]` bit 15 is set and
   bit 0 is clear, poll.
2. Writes `GCON[0x20] = 0` (with readback), then gates the clocks.

The allowed decoder types are MPEG-4, HEVC, H.264 and MPEG-1/2. VP8 and VP9 are
refused [C].

**Break/abort** (`vdec_break`, kernel) [C]:

1. `MISC[0x100] = 1`.
2. Poll until `(MISC[0x104] & 0x11) == 0x11`.
3. `VDEC[0x108] = 1`, then `0`.
4. `GCON[0x14] = 1` and `GCON[0x0c] = 1`.

The same `MISC[0x100]`/`MISC[0x104]` handshake appears in userspace as
`H264_HAL_SafeBreak@0x69070` [C].

Note that the upstream MT8192+ "racing info" code saves and restores MISC
`0x100..0x30c`. That must **not** be enabled on MT6765, because `0x100` is the
break register here [I].

### 2.3 Interrupt

- Line: GIC SPI 233, active low [H]. The stock DT describes it as level
  high, as it does almost every interrupt; the BSP never relies on the
  polarity cell. Requested as active high through the sysirq inverter,
  the line stays asserted while the core is idle (an interrupt storm
  with the status register reading 0) and the end of a decode is never
  seen. Requested active low, it fires once per decoded picture.
- Status register: `MISC[0xa4]`. Bit 16 (`0x10000`) means decode done [C,
  kernel `mtk_vcodec_intr.c`].
- Clear sequence: `MISC[0xa4] |= 0x11`, then `MISC[0xa4] &= ~0x10` [C].

This is exactly what upstream `mtk_vcodec_dec_irq_handler` does
(`VDEC_IRQ_CFG_REG 0xa4`, `VDEC_IRQ_CFG 0x11`, `VDEC_IRQ_CLR 0x10`,
`MTK_VDEC_IRQ_STATUS_DEC_SUCCESS 0x10000`).

The upstream "HW active" check (`VDEC_SYS[0]` bit 4 clear) does **not** apply.
On MT6765, `0x17000000[0]` is the inverted CG status register; VDEC is
clocked when bit 12 is **set** [I].

- One IRQ arrives per picture [I], not per slice. See §3.9.
- Stock waits on the IRQ with `H264_HAL_WaitISR@0x738e0`, which sends a command
  through `eHalCmdProc` to `VCODEC_WAITISR` [C].

### 2.4 IOMMU / SMI

- VDEC has **no larb of its own**. All VCODEC DMA goes through SMI larb1
  (`0x17010000`, power domain VCODEC, clock `VENC_SET1_VENC`) [C, DT].
- The stock `venc_gcon` node lists these M4U ports for the whole subsystem [C]:
  - `VENC_RCPU` (1,0), `VENC_REC` (1,1), `VENC_BSDMA` (1,2),
    `VENC_SV_COMV` (1,3), `VENC_RD_COMV` (1,4);
  - `JPGENC_RDMA` (1,5), `JPGENC_BSDMA` (1,6);
  - `VENC_CUR_CHROMA` (1,8), `VENC_REF_LUMA` (1,9), `VENC_REF_CHROMA` (1,10).

  `VENC_CUR_LUMA` (1,7) is defined in the header but not listed.
- Which port carries which VDEC engine (VLD read, MC read, PP write, MV
  read/write, row buffers) is selected by `VCODEC_SEL` and **unknown** [?].
  Practical rule: put every larb1 port in the VDEC device's `iommus` so that
  they all share one IOVA domain. That is what stock does, through the GCON
  node.
- DMA mask: 34 bits [C, kernel]. Registers store addresses as 32-bit values,
  often shifted (`>>4`, `>>6`, `>>8`, `>>9`). **All VDEC buffers must have
  IOVAs below 4 GiB** [I]. In every case we saw, the value is a 32-bit IOVA.

## 3. H.264 decode

### 3.1 Context layout (stock)

`Vdec_Drv_H264_open@0x54b70` stores the mapped block pointers in the HW
context [C]:

| Context offset | Block |
|---|---|
| `+0x7e8` | SYS |
| `+0x7f0` | MISC |
| `+0x7f8` | VLD |
| `+0x800` | VLD_TOP |
| `+0x808` | MC |
| `+0x810` | AVC_VLD |
| `+0x818` | AVC_MV |
| `+0x820` | PP |

### 3.2 Per-frame flow (stock)

[C, from the call graph. Inner details are in the subsections below.]

1. Take the HW lock.
2. `H264_HAL_InitVDecHW`, which is ResetHW (§3.3) followed by
   `MISC[0x160] = 0x65ff10`.
3. `H264_HAL_InitH264BarrelShift` (§3.4): points the VLD at the bitstream
   buffer.
4. `H264_HAL_GetStartCode_8530`: finds the NAL with the HW shifter.
5. `parseSliceHeaderHW@0x7a890` parses the **first** slice header of the picture
   through the HW shifter. Inside it:
   1. The fields up to `num_ref_idx_active_override` are read.
   2. `Vdec_Drv_setDecPicInfo` runs: it sizes and picks the frame buffers,
      computes the POC, writes SPS/PPS/scaling registers, and builds and
      programs the reference lists.
   3. HW ref-pic-list modification (§3.7).
   4. HW pred-weight-table parsing (§3.7).
   5. The software parses `dec_ref_pic_marking`, `cabac_init_idc`,
      `slice_qp_delta` and the deblocking fields through the shifter.
6. `H264_HAL_DecStart` (§3.8): writes the per-picture registers and triggers
   decoding.
7. Wait for the IRQ (`H264_HAL_WaitISR`), then check errors and completion
   (§3.10).
8. Scan forward for another picture in the same input buffer (second field).
   This happens in the unnamed post-decode routine at `0x62680` [C].

### 3.3 Reset / init (`H264_HAL_ResetHW@0x68740`) [C]

```
if VLD[0xf4] & BIT(15): poll until VLD[0xf4] & BIT(0)      (<= 50000 reads)
VLD[0x108]   = 0x101                        VLD soft reset assert
MISC[0x84]   = 2                            SYS_SEL: AVC/HEVC path
MISC[0x00]   = (MISC[0x00] & 0xffc00000) | 0x801ff0
MISC[0xc8]   = 0x1f7                        SPEC_CON
MISC[0xcc]   = 0x53e30182                   FUNC_CON (0x13e30182 when UFO)
MISC[0x178]  = 0xffffffe1                   (0x20 when UFO)
MISC[0xf4]   = 0                            SRST release
MISC[0x84]   = 2
VLD[0x108]   = 0                            VLD reset release
MISC[0xec]   = 1                            DCM_CON
MISC[0x04]   = 0x10
```

`H264_HAL_InitVDecHW` then writes `MISC[0x160] = 0x65ff10` [C].

`H264_HAL_ResetForError@0x68f80` performs `VLD[0x108] = 0x101`, then `0` [C].

### 3.4 Bitstream (VLD) setup

**`H264_HAL_InitH264BarrelShift@0x72f30`** [C]:

```
VLD[0xc0]     = 0x40000
AVCVLD[0x84]  = 0xae00e007
VLDTOP[0x54] |= 1
MC[0x24]      = 6
VLD[0xb4]     = (bs_iova + consumed) >> 6      ring start, 64-byte units
VLD[0xb8]     = (bs_iova + len + 0x100) >> 6   ring end
VLD[0xec]    |= 0x10000000
VLDTOP[0x28]  = IOVA of the 0x8000-byte work buffer (see 3.11)
AVCVLD[0x28c] = 1; AVCVLD[0x28c] = 0
-> InitH264BarrelShifterAlign(rptr = bs_iova + consumed, wptr = bs_iova + len + 0x100)
```

**`H264_HAL_InitH264BarrelShifterAlign@0x72450`** [C]:

```
wait VLD idle (as in reset)
VLD[0x110]   |= 1
VLD[0xb0]     = rptr                   read pointer (byte address)
VLD[0x110]    = wptr                   write pointer / end
AVCVLD[0x28c] = 1
VLD[0x108]    = 0x100; VLD[0x108] = 0  bitstream FIFO reset
VLD[0xcc]     = 0
VLD[0x8c]     = 0x100000               start fetch
poll VLD[0xe8] & 1                     fetch done (bVDecWaitVldFetchOk, <= 0x1000 reads)
VLD[0x8c]     = 0x800000               init barrel shifter
AVCVLD[0x28c] = 0
dummy read AVCVLD[0x00]
```

Buffer requirements:

- The bitstream buffer is 64-byte aligned.
- The stock driver appends `00 00 00 01 09` (an access unit delimiter) after
  the frame data [C]. It also keeps at least 0x100 bytes of slack past the end
  [C, the `+0x100` above].
- [I] The AUD gives the HW an end-of-picture start code to stop on.

**Current read pointer** (`H264_HAL_Read_VldRPtr@0x72bc0`) [C]:

- Start from the DRAM fetch pointer `VLD[0xfc]`.
- Subtract the FIFO fill computed from the read/write indices in `VLD[0xec]`
  (bits 4:0 and 12:8; bit 28 selects a 0x1c instead of 0x18 correction).
- Add the barrel-shifter bit count from `AVCVLD[0x84]` bits 21:16 (bytes = >>3,
  remainder = bits).
- If the result is below the ring start, it wraps using `VLD[0xb8]`.

### 3.5 The HW barrel shifter (used for header parsing) [C]

| Access | Effect |
|---|---|
| read `AVCVLD[0x000]` | Peek the next 32 bits; the shifter does not advance. |
| read `AVCVLD[4*n]`, 1 <= n <= 32 | Return the window, then advance by n bits. Stock uses dummy `ldr wzr` reads for this. Ghidra pseudocode drops them, so check the disassembly. |
| read `AVCVLD[0x23c]` | Return ue(v) and advance. |
| read `AVCVLD[0x240]` | Return se(v) and advance. |
| write `AVCVLD[0x2d8] = 1`, poll bit 0 clear | Search for the next start code. Used by `GetStartCode_8530` when the peek is not `00 00 01 xx` or `AVCVLD[0x84]` bit 31 is set. `AVCVLD[0x2c8]` bit 11 is checked afterwards. |

[I] The HW strips emulation-prevention bytes, because the stock code never
removes them itself.

This means a kernel driver can parse the few slice-header fields it needs with
the hardware, without a CPU bit reader. See the driver plan.

### 3.6 Sequence / picture / slice registers

**`H264_HAL_SetSPSAVLD`** [C]:

`AVCVLD[0x88]` fields:

| Bits | Field |
|---|---|
| 1:0 | `chroma_format_idc` (stock accepts only 0 and 1) |
| 5:2 | `log2_max_frame_num_minus4` |
| 7:6 | `pic_order_cnt_type` |
| 11:8 | `log2_max_pic_order_cnt_lsb_minus4` |
| 12 | `delta_pic_order_always_zero_flag` |
| 17:13 | `max_num_ref_frames` |
| 18 | `frame_mbs_only_flag` |
| 19 | `mb_adaptive_frame_field_flag` |
| 20 | `direct_8x8_inference_flag` |
| 21 | 1 (always set) |

Other writes:

- `VLDTOP[0x68] = pic_width_in_mbs_minus1 | pic_height_in_map_units_minus1 << 16`
- `VLDTOP[0x100] = bit_depth_luma_minus8 | bit_depth_chroma_minus8 << 4`
- When both bit depths are 2 (10-bit): `MC[0xcec] = 1` and `PP[0xb8c] = 1`.
  This is the 10-bit output path. It is not a target for MT6765, which is
  8-bit only in `media_codecs`.

**`H264_HAL_SetPPSAVLD`** [C]:

`AVCVLD[0x90]` fields:

| Bits | Field |
|---|---|
| 0 | `entropy_coding_mode_flag` |
| 1 | `bottom_field_pic_order_in_frame_present_flag` |
| 2 | `weighted_pred_flag` |
| 4:3 | `weighted_bipred_idc` |
| 10:5 | `pic_init_qp_minus26` (6-bit two's complement) |
| 15:11 | `chroma_qp_index_offset` (5-bit) |
| 16 | `deblocking_filter_control_present_flag` |
| 17 | `constrained_intra_pred_flag` |
| 18 | `transform_8x8_mode_flag` |
| 23:19 | `second_chroma_qp_index_offset` |

`AVCVLD[0x94]` fields:

| Bits | Field |
|---|---|
| 4:0 | `num_ref_idx_l0_default_active_minus1` |
| 9:5 | `num_ref_idx_l1_default_active_minus1` |
| 17:10 | Eight one-bit flags, [I] the per-list "scaling list present" flags (lists 0..7) |
| 25:18 | An extra byte argument [?] |

**`H264_HAL_SetSHDRAVLD1`** (slice header, part 1) [C]:

- `AVCVLD[0x8c] = (old & 0xfffe0000) | (first_mb_in_slice & 0x1fff)`
- `AVCVLD[0x98]` fields:

  | Bits | Field |
  |---|---|
  | 12:0 | Preserved |
  | 16:13 | `slice_type` (0..9 raw) |
  | 17 | `field_pic_flag` |
  | 18 | `bottom_field_flag` |
  | 19 | `direct_spatial_mv_pred_flag` |
  | 24:20 | `num_ref_idx_l0_active_minus1` |
  | 29:25 | `num_ref_idx_l1_active_minus1` |

**`AVCVLD[0x9c]`**, written in DecStart (slice header, part 2) [C]:

| Bits | Field |
|---|---|
| 6:0 | `slice_qp_delta` |
| 7..8 | `disable_deblocking_filter_idc` (starts at bit 7) |
| 12:9 | `slice_alpha_c0_offset_div2` |
| 16:13 | `slice_beta_offset_div2` |
| 18:17 | `nal_ref_idc` |
| 19 | `idr` (nal_unit_type == 5) |
| 21:20 | `cabac_init_idc` |

**POC (`H264_HAL_SetPOC`)** [C]:

- Frame:
  - `AVCMV[0x204] = TopFieldOrderCnt & 0x3ffff`
  - `AVCMV[0x208] = BottomFieldOrderCnt & 0x3ffff`
  - `AVCMV[0x200] = PicOrderCnt`
- Field: `AVCMV[0x200]` holds that field's POC.

**Scaling matrices (`H264_HAL_WriteScalingList@0x6daa0`)** [C]:

- They use an indirect port in the VLD block: `VLD[0x260]` is the address and
  `VLD[0x264]` is the data.
- For each 32-bit word, the stock code byte-swaps the four coefficient bytes,
  so the first coefficient lands in bits 31:24.
- 4x4 list `i` (0..5): 4 words, address `0x200 + 16*i + 4*k`.
- 8x8 list `i` (6..7): 16 words, address `0x200 + 0x60` (i = 6) or
  `0x200 + 0x30 + 16*i` (i = 7), plus `4*k`.
- After each data word, a second address write `0x100 + same offset` follows.
  [I] It commits or latches the word.
- Coefficients are in **raster order**, the same as the V4L2
  `scaling_matrix` control: the built-in default tables
  (`QUANT_INTRA_DEFAULT` and the others, in `.data`) start
  `6, 13, 20, 28, 13, ...` [C]. Lists 0..5 are the six 4x4 lists in spec
  order; 6 and 7 are the Intra-Y and Inter-Y 8x8 lists [C].

### 3.7 Reference picture lists

The hardware keeps three lists: P (L0 for P slices), B0 and B1. Up to 32
entries each. Stock programs the **initial** lists. The HW then applies
`ref_pic_list_modification` itself (below).

**P list init (`H264_HAL_InitPRefList@0x69260`)** [C]:

1. `MC[0x564] = 0`.
2. `AVCVLD[0x228] = 1`, then poll bit 0 clear.
3. `AVCVLD[0xa0] = MaxFrameNum` (doubled for field pictures).
4. `AVCVLD[0xa4] = CurrPicNum`.
5. For i in 0..31: `MC[0x3dc+4i] = current Y`, `AVCMV[4i] = 0`.

**P entry `idx` (`H264_HAL_SetPRefPicListReg@0x69900`)** [C]:

| Register | Content |
|---|---|
| `MC[0x3dc + 4*idx]` | Reference luma IOVA. The chroma address is implicit, at the fixed per-buffer offset (§3.11). |
| `AVCVLD[0xa8 + 4*idx]` | `PicNum` or `LongTermPicNum` in bits 18:0; bit 19 = long-term. Variants exist for frame, top and bottom. |
| `AVCMV[...]` | POC word: `POC & 0x3ffff \| coding \| dpb_slot << 23 \| (bottom ? 1 << 22 : 0) \| (long_term ? 1 << 20 : 0) \| (top_poc <= bottom_poc ? 1 << 21 : 0)`, where `coding` says how the reference was coded: `1 << 19` field picture, `1 << 18` MBAFF frame, 0 frame (§3.8.1). Frame references use two words, at `8*idx` (top) and `8*idx+4` (bottom). Field references use one. |
| `MC[0x564]` | Bitmask: bit `idx` set means the entry is a bottom field. |
| UFO only | `MC[0xb38] \|= 1 << idx`, `MC[0xb48] = 1`. |

`H264_HAL_SetPRefPicListReg_Extra` fills the unused tail with a fallback
picture: `MC[0x3dc..0x45c)` gets the fallback Y and `AVCMV[0x180..0x200)` gets
the current MV buffer address `>> 4` [C].

**B lists (`H264_HAL_SetBRefPicListReg@0x6b820`, `InitBRefList`,
`B1ListSwap`)** [C]:

| Item | L0 (B0) | L1 (B1) |
|---|---|---|
| Luma address | `MC[0x45c + 4*idx]` | `MC[0x4dc + 4*idx]` |
| PicNum | `AVCVLD[0x128 + 4*idx]` | `AVCVLD[0x1a8 + 4*idx]` |
| POC words | `AVCMV[0x80 + 8*idx]`, `+4` | `AVCMV[0x100 + 8*idx]`, `+4` |
| Bottom-field mask | `MC[0x568]` | `MC[0x56c]` |

- The PicNum and POC words have the same format as the P list.
- Co-located MV buffer of each **L1** entry:
  - `AVCMV[0x180 + 8*idx] = mv_iova >> 4`
  - `AVCMV[0x184 + 8*idx] = (mv_iova >> 4) + 2` for frame decoding
    (`direct_8x8_inference`), or `+ 4` otherwise. The second word is the
    bottom-field half.
- When `direct_8x8_inference` is set, `AVCMV[0x220] |= 0x20` [C].
- `SetBRefPicListReg` returns whether `L0[0] != L1[0]` (comparing the POC
  words). `B1ListSwap` uses this for the spec rule "if L1 has more than one
  entry and L1 == L0, swap L1[0] and L1[1]" [C/I].
- The kernel `v4l2_h264_build_b_ref_lists()` already applies that rule, so the
  driver can program its result directly [I].

**HW list modification and weights** [C]:

- `H264_HAL_Reording`: `AVCVLD[0x22c] = 1`, then poll for non-zero (1.5 ms
  timeout). The hardware parses `ref_pic_list_modification()` from the
  bitstream and rewrites its lists.
- `H264_HAL_PredWeightTable`:
  1. `MISC[0xf0] |= 1`.
  2. `AVCVLD[0x230] = 1`, then poll for non-zero (1.5 ms timeout).
  3. Clear bit 0 of the register again.

  The hardware parses `pred_weight_table()` itself.
- Both are triggered while the shifter is positioned at that syntax element.
  Software never sees the modification commands or the weights.

### 3.8 Decode start (`H264_HAL_DecStart@0x6ea70`) [C]

The registers below are written in this order. `Y` is the current luma IOVA
and `Coff` is the chroma offset inside the frame buffer (§3.11).

```
AVCMV[0x220]  |= 0x20                     if direct_8x8_inference
MISC[0x04]     = 3
MC[0x90]       = <ctx byte 7> (= 4)       skipped in deinterlacer-output mode (ctx byte 0x16)
VLDTOP[0x58]   = 0xffffffff
MC[0x208]      = pic width  (pixels)
MC[0x20c]      = pic height (pixels)
MISC[0x04]     = 0x10
VLDTOP[0x70]   = width | height << 16
AVCVLD[0x280]  = 0xbfdfb0f7               error-detection enable mask
AVCVLD[0x26c]  = 0xbfdfb0f7               (same value, second mask)
MC[0x220]      = 1
  -- UFO-only block: MC 0xaf0/0xa60/0xae8/0xaec/0xa5c/0xaf4/0x55c --
MC[0x224]      = Y >> 9                   output luma, 512-byte units
MC[0x228]      = (Y + Coff) >> 8          output chroma, 256-byte units
MC[0x250]      = 1
MC[0x238]      = 3
MC[0x260]      = width_mbs - 1
MC[0x264]      = height_mbs - 1           of the picture: half the frame for a field
MC[0x22c]      = width_mbs                output pitch in MBs [I]
MC[0x850]      = (Y + Coff*3/2) >> 4      [I] end of frame buffer, write guard
MC[0x854]      = Y >> 4
MC[0x858]      = 1
MC[0x5e4]      = 0x20000
MC[0x560]      = Y
MC[0x55c]      = Coff
MC[0x980]      = width_mbs
AVCVLD[0x2c8]  = 0xf900a03b               [?] decoder mode / error-concealment control
AVCMV[0x20c]   = cur_mv_iova >> 4  (+2 or +4 for a bottom field)  current MV write buffer
AVCVLD[0x9c]   = <slice header part 2, see 3.6>
if CABAC:
  AVCVLD[0x234] = 1; poll AVCVLD[0x25c] bit 25 clear    CABAC init / align
MC[0x5e4]     |= 0x1000
normal:        MC[0x920] |= 0x1000000; MC[0x768] = (MC[0x768] & ~7) | <ctx byte 7>
deinterlacer:  PP[0x3c] &= ~0x10000000; MC[0x920] &= ~0x1000000  (MC[0x768] untouched)
MISC[0xf0]    |= 1
VLDTOP[0x6c]   = total MBs in picture (a field counts half the frame)
VLDTOP[0x50]   = 0xffffffff
MC[0xa20]      = row buffer A IOVA (0xf000 bytes, see 3.11)
MC[0xa24]      = row buffer B IOVA (0x1e000 bytes)
AVCVLD[0x2d0]  = 0x1201
AVCVLD[0x2d4]  = 0x204008
VLDTOP[0x9c]   = (old & 0xffffe000) | 0x400
MISC[0x28]    |= 1
MISC[0x3c]     = frame buffer pool low IOVA     PP write range guard (start)
MISC[0x40]     = frame buffer pool high IOVA    PP write range guard (end)
MISC[0x54]     = MV buffer pool low IOVA        MV write range guard (start)
MISC[0x58]     = MV buffer pool high + MV size  MV write range guard (end)
AVCVLD[0x84]   = 0xae00e007                     (0xae80e007 in one stock mode [?])
AVCVLD[0x238]  = 1                              ===> START
```

Notes:

- `<ctx byte 7>` is set to 4 at open time [C]. [I] It is an output-mode
  selector.
- ctx byte 0x16 selects between the two output branches above [C]. The
  decode entry point sets it to 1 only for interlaced streams when the
  stock deinterlacer is not bypassed (`mDIBypass`), and to 0 otherwise.
  The open driver always takes the normal branch: interleaved frames, for
  frames and fields alike. (Earlier revisions of these notes read the
  branch as frame/field; that was wrong.)
- ctx byte 3 is the picture structure (1 top, 2 bottom, 3 frame), ctx
  byte 0x15 is "structure == frame", ctx byte 0x14 is "IDR" [C,
  `Vdec_Drv_H264_initMaxBufferSize`, `parseSliceHeaderHW`].
- Several writes are followed by dummy readbacks; they act as posting
  barriers.

### 3.8.1 Field (PAFF) and MBAFF pictures [C]

Each field is a separate decode run into the same frame buffer: the same
`MC[0x224]/[0x228]` output addresses, with `AVCVLD[0x98]` bits 17/18
(field_pic, bottom_field) telling the core which lines to write. The
differences from a frame picture:

| Item | Field picture |
|---|---|
| `AVCVLD[0xa0]` MaxFrameNum | doubled (`InitPRefList`: `n << !frame`) |
| `AVCVLD[0xa4]` CurrPicNum | `2 * frame_num + 1` |
| `AVCMV[0x200]` | the field's own POC only; `0x204/0x208` not written (`SetPOC`) |
| `MC[0x264]`, `VLDTOP[0x6c]` | field height in MBs, field MB count |
| `AVCMV[0x20c]` | current MV buffer `>> 4`, plus 2 (direct_8x8_inference) or 4 for a bottom field |
| List entry `i` | one field per entry (up to 32): luma at `MC[list + 4i]`, PicNum at `AVCVLD[list + 4i]`, **one** POC word at `AVCMV[list + 4i]` |
| POC word | as for frames but without bit 21 (top-first); bit 22 set for a bottom field |
| Bottom-field mask | bit `i` of `MC[0x564]` (P), `MC[0x568]` (B0), `MC[0x56c]` (B1) for bottom-field entries |
| PicNum | `2 * FrameNumWrap + 1` for the same parity as the current field, `2 * FrameNumWrap` for the opposite one; long-term: same with LongTermFrameIdx. The stock reference struct keeps all six variants (frame/top/bottom x short/long at `+0x34/+0x30`, `+0x38/+0x28`, `+0x3c/+0x2c`). |
| L1 co-located MV | `AVCMV[0x180 + 4i]` = MV buffer `>> 4` for a top-field reference, `+ 2/4` for a bottom-field one |

The reference struct's `+0x20/+0x24` words (top and bottom field) give how
the reference was coded [C, `Vdec_Drv_setDecPicInfo@0x525e0`, from the frame
buffer record at `+0x64/+0x68`]: `1 << 19` when it was a field picture,
`1 << 18` when it was a frame of an SPS with `mb_adaptive_frame_field_flag`,
otherwise 0. Stock adds them to the POC words of every list (`SetBRefPicListReg`,
`SetPRefPicListReg`); the current picture's own POC registers (`SetPOC`) do
not carry them. [H] Without them, B pictures of interlaced streams (field and
MBAFF, spatial and temporal direct) decode with a few wrong macroblocks while
I and P pictures are exact; with them the field, PAFF and MBAFF conformance
streams decode bit-exact. B-list words are `(POC & 0x3ffff) + word + flags`;
stock P-list words are `word + flags` with no POC term (P prediction does
not use POCs). The open driver writes the POC in both, which the P lists
ignore [H].

MBAFF frames need nothing beyond `AVCVLD[0x88]` bit 19: they use the frame
list layout (two POC words per entry, two co-located MV words) and the
frame height [C: no MBAFF-specific branch in `DecStart` or the list code].

### 3.9 One picture per start

[H] One `AVCVLD[0x238] = 1` decodes **all slices of the picture**. The
evidence:

- The stock driver parses only the first slice header in software.
- `bIsH264VDecComplete` compares the HW MB position (`MC[0x28]` = MB x,
  `MC[0x2c]` = MB y) with the last MB of the picture.
- After the IRQ, the post-decode routine at `0x62680` scans forward for a new
  picture, meaning a slice with `first_mb_in_slice == 0` (the second field). It does not look for
  more slices of the same picture.
- The HW therefore parses the headers of later slices itself, including
  modification and weights.

Confirmed on hardware with the multi-slice conformance streams. The core
takes the lists of later slices from the initial lists, so all three (P, B0,
B1) must be programmed whatever the first slice's type: pictures that mix
I, P and B slices (CABAST3_Sony_E, CABASTBR3_Sony_B) are otherwise wrong.

### 3.10 Completion and errors [C]

| Item | How it is read |
|---|---|
| IRQ | §2.3. |
| Picture complete | `AVCVLD[0x278]` bit 31 (`H264_HAL_DecPicComplete`). |
| Error status | `AVCVLD[0x280] & AVCVLD[0x284]` (`H264_HAL_GetErrMsg`): the enable mask ANDed with the raw error bits. 0 = OK. Stock also accepts 8 when the picture is complete. |
| First error MB | `AVCVLD[0x2e4]`: x in bits 22:14, y in bits 31:23. |
| Overflow guards | `MISC[0x6c]` bit 2 = PP write outside `MISC[0x3c..0x40]`; bit 5 = MV write outside `MISC[0x54..0x58]`. |
| Current MB | `MC[0x28]` (x), `MC[0x2c]` (y). |
| Recovery | `H264_HAL_ResetForError`, then ResetHW before the next picture. |
| CRC | `H264_HAL_GetYCbCrCRC` reads `MISC[0x0c..0x24]`. Usable for bit-exact tests against stock. |

### 3.11 Buffers and the output format

**Output format: MediaTek 16x32 block mode, 8-bit, two planes. This is
`V4L2_PIX_FMT_MM21`.** [I, strong] The evidence:

- Sizing [C, `Vdec_Drv_setDecPicInfo@0x525e0`]:
  - luma = `align(W, 16) * 32 * ceil(H / 32)`;
  - chroma = luma / 2.
  This is the same sizing as MT8173 MT21 and MT8183 MM21.
- The output registers take luma in 512-byte units (`>> 9`, exactly one 16x32
  luma tile) and chroma in 256-byte units (`>> 8`, one 16x16 interleaved CbCr
  tile).
- `MC[0x22c]` holds the pitch in MBs.
- No register write we found selects a raster/linear output. [?] Whether PP
  can write linear NV12 is unknown. MT8173, the same generation, cannot, which
  is why MT21 exists.

**Frame buffer layout per picture** [C, setDecPicInfo / AllocateFBuf]:

- Luma at `Y`, chroma at `Y + Coff`.
- Stock uses a single allocation with `Coff = align(luma_size, 4096)`; the
  total is aligned to 512.
- Two separate dma-bufs (MM21 is a two-plane format) also work, because luma
  and chroma are programmed separately in `MC[0x224]`/`MC[0x228]`. But the
  reference lists carry **only the luma address**, so [I] the HW derives the
  reference chroma as `ref_Y + Coff`, using the `MC[0x55c]` value. **Therefore
  every capture buffer must use the same `Coff`, and that is easiest with a
  single contiguous allocation per frame.**

  For V4L2 this means using `MM21` with the two planes in one buffer
  (`num_planes = 1` mplane, or a fixed offset). Otherwise the driver must
  verify that `chroma_iova - luma_iova` is constant [?]. This needs a test.
- Stock fills new frames with Y = 0x10 and C = 0x80 [C].
- UFO (MTK lossless frame compression) is optional. It is enabled by context
  flag `0xa6c` and adds a length table of `(luma/256 + 0xbf) & ~0x3f` bytes.
  We do not use it.

**Working buffers** [C, `Vdec_Drv_H264_open`]:

| Buffer | Size | Alignment | Use |
|---|---|---|---|
| MV / co-located buffers, x17 (one per DPB slot plus the current picture) | `(W/16)*(H/16)*64 + 0x200` (64 bytes per MB) | 4096 | `AVCMV[0x20c]` (current), `AVCMV[0x180+]` (L1 co-located), guard `MISC[0x54/0x58]`. |
| Row buffer A | 0xf000 | 0x800 | `MC[0xa20]`. Fixed size, [I] covers 4096 px wide (240 bytes per MB column). |
| Row buffer B | 0x1e000 | 0x800 | `MC[0xa24]`. 480 bytes per MB column [I]. |
| Bitstream | frame size + 0x500, minimum = `InputBuffSize` default | 64 | §3.4 |
| VLD work buffer | 0x8000 | 0x400 | `VLDTOP[0x28]`, written in InitH264BarrelShift [C]. Purpose unknown [?]. |

The row buffers are [I] the intra-prediction and deblocking line buffers.
They correspond to the MT8173 `PRED_RD`/`PRED_WR` IOMMU ports.

**Limits:** stock allows a DPB of 16 plus the current picture (17 MV
buffers). The maximum is 4096x2176 for HEVC and 3840x2160 for AVC. The
1080p30 performance point is from `media_codecs` [C].

## 4. HEVC

These values come from `H265_HAL_*` and the H265 driver layer in
libvcodecdrv. The H265 context stores its block pointers at `+0x20` (SYS),
`+0x28` (MISC), `+0x30` (VLD), `+0x38` (VLD_TOP), `+0x40` (MC), `+0x48`
(HEVC_VLD, "HEVLD" below), `+0x50` (AVC_MV, "MV" below) and `+0x58` (PP)
[C, `Vdec_Drv_H265_open`].

Two quirks:

- The trace strings still print old `0x1602xxxx` addresses (an MT8173-style
  map). The real mapping is `0x1704xxxx`.
- The HEVC entropy block is at `0x17048000` (DT reg name `hevc`). The MV
  block is shared with AVC at `0x17043000`.

Open driver: `vdec/vdec_hevc_req_mt6765_if.c` (`V4L2_PIX_FMT_HEVC_SLICE`,
frame based, Annex-B; controls SPS, PPS, SCALING_MATRIX, DECODE_PARAMS).

### 4.1 Per-picture flow (stock) [C, slice handler `0xc5510`, `H265_Vdec_Drv_setDecPicInfo@0xc01f0`, end handler `0xcf790`]

1. `H265_HAL_InitVDecHW` = `ResetHW`.
2. `InitH265BarrelShift` at the access-unit offset.
3. `GetStartCode_PicStart`, then `parseSliceHeaderHW` (first slice only).
4. `setDecPicInfo`: `ApplyRefPicList`, `SetRefPicList`,
   `HAL_SetRefPicListReg`, `HAL_SetPicInfoReg`, scaling lists,
   `SetSHDRHEVLD`, `SetSPSHEVLD`, `SetPPSHEVLD`, `initTilesInfo` +
   `SetTilesInfo`, then `SetStillImageInfo` (profile 3 only) or
   `SetWrapperOffset` (above 2048x1088).
5. `ESL_Setting` when W > 2560 and H > 1440. It writes nothing in this
   build [C, `H265_HAL_ESL_Setting@0xd0c60`].
6. `DecStart`, `WaitISR`, then the completion check (§4.9).

[I, strong] One start decodes the whole picture, exactly as for AVC (§3.9):
only the first slice header is parsed in software and completion is judged
by the LCU position reaching the last CTB. The open driver relies on this.

The open driver writes the SPS/PPS/tile registers **before** walking the
slice header, because the HW-assisted parsers (§4.5) read them. Stock writes
them after, and works only because the registers keep the previous
picture's values [I].

### 4.2 Reset (`H265_HAL_ResetHW@0xd5320`) [C]

1. If `VLD[0xf4]` bit 15 is set, poll `VLD[0xf4]` bit 0.
2. `VLD[0x108] = 0x101`, `MISC[0xf4] = 0`, `MISC[0xc8] = 0xff`,
   `MISC[0xcc] = 0x77e30182`, `MISC[0x178] = 0x60`, `MISC[0x84] = 2`,
   `VLD[0x108] = 0`, `MISC[0xec] = 1`, `MISC[0x04] = 0x100`.

### 4.3 Bitstream and barrel shifter [C, `InitH265BarrelShift@0xe1390`, `InitH265BarrelShifter@0xe06d0`]

- `HEVLD[0x84] = 1`, `VLD[0xec] = 0x10000000`.
- VFIFO: `VLD[0xb4] = buf_start >> 6`, `VLD[0xb8] = (end + 0x200) >> 6`,
  where `end` is the end of the data. Stock appends `00 00 00 01 ff` after
  the access unit and keeps 0x200 bytes of slack.
- Wait idle as in reset, `VLD[0xb0] = rptr`, `VLD[0x110] = (end + 0x200) &
  ~0x3f`, `VLD[0x108] = 0x100` then 0, `VLD[0x8c] = 0x100000`, poll
  `VLD[0xe8]` bit 0, `VLD[0x8c] = 0x800000`.
- Stock then skips `rptr & 0xf` bytes with a loop that tests
  `HEVLD[0x84]` bits 24..27 [?]. The open driver avoids it: it starts at
  `rptr & ~0xf` and lets the start-code search find the slice [I].
- Reads: `HEVLD[4*n]` (n = 1..31) shifts n bits and returns the 32-bit peek
  from before the shift; `HEVLD[0]` peeks. `HEVLD[0x98]` = ue(v),
  `HEVLD[0x9c]` = se(v). Emulation prevention is removed by the HW [I].
- `HEVLD[0x84]` bits 13..8: bit position. Stock does byte_alignment() as
  `rem = bits 10..8; if (rem) shift 8 - rem` [C, `H265_HAL_TrailingBits`],
  which does nothing when the header already ends on a byte boundary.
  byte_alignment() always starts with a one bit, though, so it is then a
  whole byte. The open driver shifts `8 - rem` bits in every case: shifting
  nothing made the core start the slice data a byte early and stop at the
  last CTB with an error, in a fifth of the JCT-VC conformance streams
  [hardware].
- `HEVLD[0x88]` bit 8 pulsed = reset the bit counter, done at the start of
  the slice header [C, `ResetBitsCount`].
- Start-code search: `HEVLD[0x84] |= 0x10`, `HEVLD[0x94] = 0x100`, poll
  bit 8 clear. The peek then shows `000001xx` or `00000001`
  [C, `GetStartCode_PicStart`].

### 4.4 Sequence and picture registers [C, `SetSPSHEVLD@0xd8f00`, `SetPPSHEVLD@0xd9580`]

`log2_ctb = log2_min_cb + log2_diff_max_min_cb`; CTB counts are rounded up.

| Register | Content |
|---|---|
| `VLDTOP[0x68]` | `(h_ctb - 1) << 16 \| (w_ctb - 1)`, 12 bits each |
| `VLDTOP[0x70]` | `width \| height << 16` |
| `VLDTOP[0x94]` | `h_ctb << 16 \| w_ctb` |
| `VLDTOP[0x100]` | `bit_depth_luma_minus8 \| bit_depth_chroma_minus8 << 4` |
| `HEVLD[0xa0]` | 1:0 chroma_format_idc, 2 pcm, 3 **PPS** lists_modification_present, 4 amp, 5 sao, 6 pcm_loop_filter_disabled, 7 sps_temporal_mvp, 11:8 pcm luma depth-1, 15:12 pcm chroma depth-1, 21:16 num_long_term_ref_pics_sps, 22 long_term_ref_pics_present, 30:24 num_short_term_ref_pic_sets |
| `HEVLD[0xa4]` | 4:0 log2_max_poc_lsb, 10:8 bits of an st RPS index, 14:12 bits of an lt_idx_sps (both `max(1, ceil(log2 N))`), 16 strong_intra_smoothing |
| `HEVLD[0xa8]` | 2:0 log2_min_cb, 6:4 log2_ctb, 10:8 log2_min_tb, 14:12 log2_max_tb, 18:16 log2_min_pcm, 22:20 log2_max_pcm, 26:24 max_th_depth_inter, 30:28 max_th_depth_intra |
| `HEVLD[0xac]` | 0 sign_data_hiding, 1 cabac_init_present, 2 constrained_intra, 3 transform_skip, 4 weighted_pred, 5 weighted_bipred, 6 output_flag_present, 7 transquant_bypass, 8 dependent_slices, 9 entropy_coding_sync, 11 slice_header_extension, 19:16 / 23:20 num_ref_idx_l0/l1_default_minus1, 26:24 log2_parallel_merge_level, 30:28 num_extra_slice_header_bits |
| `HEVLD[0xb0]` | 0 cu_qp_delta, 1 slice_chroma_qp_offsets_present, 6:4 `log2_ctb - diff_cu_qp_delta_depth`, 14:8 `26 + init_qp_minus26`, 20:16 cb_qp_offset, 28:24 cr_qp_offset |
| `HEVLD[0xb4]` | 0 tiles, 12:8 columns-1, 20:16 rows-1, 24 loop_filter_across_tiles |
| `HEVLD[0xb8]` | 0 loop_filter_across_slices, 1 deblocking_control_present, 2 override_enabled, 3 pps_deblocking_disabled, 8:4 beta_offset_div2, 13:9 tc_offset_div2 |

**Tiles** [C, `initTilesInfo@0xeef60`, `SetTilesInfo@0xd9fd0`]: two
512-bit maps, one bit per CTB column (row) set on the **last** CTB of each
tile column (row), including the picture edge. Columns:
`HEVLD[0x140..0x17c]`, rows `HEVLD[0x180..0x1bc]`; positions >= 512 go to
`HEVLD[0x1c0]` / `[0x1d0]`. Always written, one tile when tiles are off.
Uniform spacing uses `((i+1)*N)/n - (i*N)/n`.

### 4.5 Slice header (`H265_parseSliceHeaderHW@0xef8c0`) [C]

Software walks the first slice segment header in spec order with the HW
readers. Writes made during the walk:

- after `pic_output_flag` (first slice): `HEVLD[0xbc]` = 24:20
  `ceil(log2 PicSizeInCtbsY)`, 29:28 slice_type, 30 dependent, 31 IDR;
- for P/B, right after `num_ref_idx_active_override`: `HEVLD[0xc4]` low byte
  `(l1-1) << 4 | (l0-1)` (l1 count 0 for P, so 0xf);
- if lists_modification_present and NumPicTotalCurr > 1:
  `HEVLD[0xcc] = N & 0xf | ceil(log2 N) << 4`, then `HEVLD[0x94] = 0x10`,
  poll bit 4: **the HW parses ref_pic_lists_modification()**;
- if weighted prediction applies: `HEVLD[0x94] = 1`, poll bit 0: **the HW
  parses pred_weight_table()**.

st_ref_pic_set() and the long-term fields are parsed in software. The open
driver takes `NumDeltaPocs[RefRpsIdx]` from
`decode_params.num_delta_pocs_of_ref_rps_idx` and NumPicTotalCurr from the
three `num_poc_*` counts.

`SetSHDRHEVLD@0xd9990` [C]:

| Register | Content |
|---|---|
| `HEVLD[0xc0]` | 5 sao_luma, 6 sao_chroma (ANDed with the SPS flag), 7 cabac_init, 14:8 SliceQpY, 20:16 slice+pps cb offset, 28:24 slice+pps cr offset |
| `HEVLD[0xc4]` | 3:0 l0 active-1, 7:4 l1 active-1, 11:8 collocated_ref_idx, 14:12 MaxNumMergeCand, 20:16 beta_div2, 25:21 tc_div2, 26 slice_temporal_mvp, 27 collocated_from_l0, 28 mvd_l1_zero, 29 slice_loop_filter_across_slices, 30 slice_deblocking_disabled |
| `HEVLD[0xc8]` | 4:0 NumDeltaPocs[RefRpsIdx] (inter-predicted RPS, else 0), 13:8 NumDeltaPocs of the last explicitly coded RPS [? stock leaves it stale when the SPS RPS is used; the open driver writes the slice's value or 0], 20:16 num_long_term_sps + num_long_term_pics, 28:24 num_long_term_sps |
| `HEVLD[0xcc]` | `N & 0xf \| ceil(log2 N) << 4`, N = NumPicTotalCurr |
| `HEVLD[0xf4]` | `nal_unit_type << 8 \| 0xffff0015` |

### 4.6 Reference lists (`H265_HAL_SetRefPicListReg@0xd6700`) [C]

Stock DPB slot ids are `slot + 1` (5 bits). The open driver uses the
capture buffer index + 1, so at most 31 capture buffers.

- `MC[0xa60]` = UFO enable (0x11) or 0.
- Error concealment block (stock property `vendor.mtk.vdec.h265.ec`,
  default **on** [C]): all 16 entries of both lists preset to the nearest
  picture; `HEVLD[0xe0] = 0xfffefffb`, `HEVLD[0xd0]` = bitstream size + 5,
  `HEVLD[0xd4] = 0x4011d01`, `PP[0x40] = 0xf011`, `MV[0x210]` = 16 x index
  of the L0 entry nearest in POC. The open driver writes the same.
- Lists are **RefPicListTemp0/1** (before modification), repeated
  cyclically over 16 entries: L0 = StCurrBefore, StCurrAfter, LtCurr; L1 =
  StCurrAfter, StCurrBefore, LtCurr. The HW applies list_entry_lX itself
  [I, strong: the HW parses the modification syntax].

| Register | Content (i = 0..15) |
|---|---|
| `MC[0x45c+4i]` / `MC[0x4dc+4i]` | L0 / L1 luma address |
| `MC[0xbe0+4i]` / `MC[0xc60+4i]` | L0 / L1 chroma address |
| `MV[0x00+4i]` / `MV[0x40+4i]` | L0 / L1 co-located MV buffer `>> 4` |
| `MV[0x338+4i]` / `MV[0x378+4i]` | `(id << 8) & 0x1f00 \| (u8)clip3(-128, 127, POCcur - POCref)` |
| `MV[0x324]` | long-term bit per entry: L0 in 15:0, L1 in 31:16 |
| `MV[0x328..0x334]` | ids of the long-term pictures of the RPS, one byte each |
| `MV[0x320]` | 1 when no active L0/L1 entry follows the current picture in POC (NoBackwardPredFlag), 0 for I |
| `MV[0x20c]` | current MV buffer `>> 4` |
| `MC[0xb5c]` | 1 |

### 4.7 Output and scaling lists

`H265_HAL_SetPicInfoReg@0xd8160` [C]:

- `MC[0xaf8] |= 0x100`; `MC[0x208]/[0x20c]` = width/height;
- `MC[0x980]` = pitch / 16, stock pitch = `align(W, 64)`;
- `MC[0x934]` = chroma offset; `MC[0x220] = 1`;
- `MC[0x224] = Y >> 9`, `MC[0x228] = (Y + Coff) >> 8`;
- `MC[0x22c]` = CTB-aligned width / 16 (not the pitch);
- `MC[0x238]` = 3 (2 for 4:0:0); `MC[0x250] = 1`;
- `MC[0x260]/[0x264]` = CTB-aligned width/height / 16 - 1;
- bit depth > 8: `MC[0xcec] = 1`, `PP[0xb8c] = 1`, `PP[0xb90] = 1`.

**Output format: MM21 as for AVC** [I], buffers padded to 64x64 so whole
CTBs fit (stock sizes with `align(W, 64)` x `align(H, 64)`) [C,
`H265_parseSPS`]. Main10 output would be a different MediaTek 10-bit
layout; the open driver rejects bit depth > 8 with `-EOPNOTSUPP`.

**MV buffers** [C]: `(H/16) * W * 4 + 0x200` bytes per picture, 17 of them.

**Scaling lists** [C, `setDecPicInfo`, `WriteScalingListVLD@0xd6260`,
`WriteScalingListPP@0xd60c0`]:

- `PP[0x630]` = scaling_list_enabled (always written).
- `PP[0x634]` = DC 16x16 lists 0..3, `PP[0x638]` = DC 16x16 4..5 and
  32x32 0..1, one byte each, first in the low byte.
- `PP[0x504] = 1`; then through the VLD port, `VLD[0x260]` = word index
  (0, 1, 2...), `VLD[0x264]` = data; then `PP[0x504] = 0`.
- Order: 6 x 4x4 (4 words), 6 x 8x8, 6 x 16x16, 2 x 32x32 (16 words each,
  8x8 coefficients). Lists are raster order; each word holds four rows of
  one column, top row in the low byte; 8x8 lists go column by column, rows
  0..3 then 4..7. 248 words in all.
- With no lists in SPS or PPS, the H.265 default tables apply. The open
  driver uses them when the matrix control is all zero (never set).

**Large pictures** [C, `SetWrapperOffset@0xdc8b0`]: above 2048x1088 the PP
SRAM partition `PP[0xb4..0xd0]`, `PP[0xb04..0xb0c]`, `PP[0xc00]` is
programmed from the 64/32-aligned size; implemented, unreachable on this
SoC (1080p limit). `SetStillImageInfo` (Main Still Picture, extra working
buffers) is not implemented [?]: V4L2 does not pass profile_idc.

### 4.8 Start [C, `H265_HAL_DecStart@0xdd0d0`]

Dummy read of `HEVLD[0]`, then `HEVLD[0x90] = 1`.

### 4.9 Completion and errors [C, end handler `0xcf790`]

| Item | How it is read |
|---|---|
| Error status | `HEVLD[0xe0] & (HEVLD[0xe4] \| HEVLD[0xe8])` (`GetErrMsg`) |
| Position | `HEVLD[0x12c]`: CTB x in 15:0, y in 31:16 (`GetLCUxy`) |
| Picture complete | `HEVLD[0x278]` bit 31 (`DecPicComplete`) |
| Success | error 0 **and** position = last CTB |
| Concealment | `TriggerVPmode`: copies a reference over the damaged area, using `VLDTOP[0xd8..0x10c]` and `MISC[0xa4] \|= 0x100000`. Not used by the open driver. |

### 4.10 Open driver status

Supported: Main profile (8-bit 4:2:0), all slice types, multiple slices and
dependent slice segments (HW-parsed), tiles (uniform and explicit), WPP,
scaling lists (incl. defaults and DC), PCM, short- and long-term references,
RPL modification and weighted prediction (HW-parsed), SAO, deblocking
overrides, slice header extensions, up to 1080p on this SoC.

Rejected: bit depth > 8, chroma formats other than 4:2:0, separate colour
planes (`-EOPNOTSUPP`); more than 31 capture buffers.

Tested on hardware through the Codec2 V4L2 component with the JCT-VC
HEVC_V1 conformance suite: all 129 Main streams within the limits of the
core decode bit-exact (MD5 of every frame), which covers the aligned-down
shifter start and HW start-code search (§4.3), `HEVLD[0xc8]` (§4.5), widths
that are not multiples of 64, the MM21 layout and reference addresses, and
multi-slice, tiles, WPP, long-term, weighted and scaling list streams. The
other 18 are Main 10 (10), larger than 8704 macroblocks (PICSIZE_A..D), or
2560x1600 (AMP_A/B, TUSIZE_A); the driver rejects them.

The terminator bytes are written after vb2 synced the OUTPUT buffer for the
device, and DMA-BUF clients such as Codec2 map it cached, so they need a
sync of their own (`mt6765_vdec_bs_append()`): without it the core can see
stale bytes after the access unit.

## 5. MPEG-4 / H.263, MPEG-2, VC-1 (survey only)

- **MPEG-4 Part 2 / H.263.** The software is `mpeg4_dec_*`,
  `mpeg4_parse_{VOS,VSO,VO,VOL,VOP}` and `mpeg4_part2_risc_settings` (about
  2400 lines of register programming). H.263 (short header) goes through the
  same MPEG-4 path.

  It uses the common VLD (`0x17040000`), VLD_TOP, MC and PP, with base pointers
  set by `mpeg4_hw_reg_init`. It uses neither AVC_VLD nor HEVC_VLD. The
  kernel decoder type is `MP4_DEC` (2).

  Register-level detail is not yet extracted. V4L2 has no stateless MPEG-4
  API, so a stateless driver cannot expose it upstream today.
- **MPEG-2.** Decoded in hardware; the open driver implements it as
  `V4L2_PIX_FMT_MPEG2_SLICE`. See §5.1.
- **VC-1.** `gVC1_DRV_IF`. Not analysed. V4L2 has no stateless API for it.
- **VP8 / VP9.** Software on stock. See §2.1 for possible VP8 HW blocks [?].
  VP9 is not supported in hardware on MT6765 [I, `media_codecs` and the kernel
  lock policy].

### 5.1 MPEG-1/2

**Hardware support.** The VDEC decodes MPEG-1 and MPEG-2 itself; there is no
software path:

- `media_codecs_c2.xml` lists `c2.mtk.mpeg2.decoder`: 16x16 to 2048x1088,
  1..8704 macroblocks, 261120 MB/s, 1920x1088 at 30 fps, 60 Mbit/s [C].
- The kernel hardware-lock type for it is `VAL_DRIVER_TYPE_MP1_MP2_DEC` (9),
  and the stock HAL locks with type 9 [C, BSP `val_types_public.h`,
  emulation].
- `mpeg2_risc_settings@0x91a20` builds a full register command list per
  picture and waits for the decode IRQ [C].
- `mpeg2_get_addr_base` uses the base table `{SYS 0x17000000, MISC 0x17045000,
  VLD 0x17040000, VLD_TOP 0x17040800, MC 0x17041000, AVC_VLD 0x17042000,
  AVC_MV 0x17043000, PP 0x17044000}` [C]. AVC_VLD and AVC_MV are not
  touched for MPEG-2 [C].

**Method.** `mpeg2_risc_settings` was executed in a CPU emulator with the
real `libvcodecdrv.so` and `libvcodec_utility.so`, and with `eHalCmdProc`
replaced by a logger. The picture parameters were varied one at a time and
the resulting register writes compared. The register meanings below come
from those differences and from the decompiled code. No stock code or
tables are reused.

`eHalCmdProc` command types needed to read the lists [C]:

| Type | Meaning |
| --- | --- |
| 0 / 1 | lock / unlock the core (value = driver type) |
| 2 | write |
| 3 | read |
| 6 | read-modify-write: `reg = (reg & mask) \| value` |
| 0xb | set the IRQ timeout (ms) |
| 10 | wait for the IRQ |
| 0xd | poll until `reg & mask` |

Type 6 is **not** a poll. For example, `VLD[0x1d0]` "val 0x100 mask
0xfffffeff" in the AVC lists sets bit 8.

**Where decoding starts.** The software parser in `mpeg2_dec_decode@0x8d410`
parses everything up to the picture coding extension. It leaves the bit
pointer on the first slice start code (`MPEG2_Next_Start_Code` peeks, it does
not consume). The hardware then decodes all slices of one picture (frame or
field) in a single run [C]. For a field pair, the stock driver runs twice on
the same input [C]: `ctx+0x24f` set means "first field, decode another".

**Per-picture sequence** [C unless marked]:

1. Reset:
   - `VLD[0x108] = 0x101`
   - `MISC[0xc8] = 0x1fe`
   - `MISC[0xcc] = 0x7f5a15dd` (`0x7f5a151d` with UFO; not used)
   - `MISC[0x178] = 0xfffffffb`
   - `MISC[0xf4] = 0`
   - `MISC[0x84] = 1` (AVC uses 2)
   - `VLD[0x108] = 0`
   - `MISC[0xec] = 1`
   - `MISC[0x04] = 1`
2. Bitstream (`eBufInitBS@0x1c5a0` in `libvcodec_utility.so`, format 9):
   - `VLD[0xb4] = base >> 6`
   - `VLD[0xb8] = ((base + len) >> 6) + 10`
   - `VLD[0xb0] = base`
   - `VLD[0x110] = base + len + 0x240`
   - `VLD[0x108] = 0x100`, then `0`
   - `VLD[0x9c] = 0x30fff`
   - `VLD[0xec] |= BIT(28)`
   - `VLD[0x8c] = 0x100000`, then poll `VLD[0xe8]` bit 0
   - `VLD[0x8c] = 0x800000`
   - read `VLD[0xf0]`

   The bits already consumed by software are then skipped through the VLD
   shifter: a read of `VLD[4*n]` advances n bits, in 24-bit steps
   (`VLD[0x60]`). A final read of `VLD[0xf0]` follows.

   MPEG-1/2 uses the shifter of the VLD block, not AVC_VLD.
3. Picture word `VLD[0x88]`:

   | Bits | Field |
   | --- | --- |
   | 31:30 | picture_structure |
   | 29 | frame_pred_frame_dct |
   | 28 | concealment_motion_vectors |
   | 27 | q_scale_type |
   | 26 | top_field_first |
   | 25 | full_pel_forward_vector (MPEG-1) |
   | 24 | full_pel_backward_vector (MPEG-1) |
   | 23:21 | picture_coding_type |
   | 20 | intra_vlc_format |
   | 19:18 | intra_dc_precision |
   | 17 | alternate_scan |
   | 15:0 | f_code[0][0], [0][1], [1][0], [1][1], 4 bits each |

   For MPEG-1, f_code[0][*] = forward_f_code and f_code[1][*] =
   backward_f_code. repeat_first_field and progressive_frame are not
   programmed.
4. `VLD[0x90]`:
   - bit 31: MPEG-1;
   - bit 30: MPEG-2;
   - bits 27:20: macroblock rows, `ceil(vertical_size / 16)` in the stock
     driver;
   - low bits: `0x1ff` [? meaning].
5. `VLD_TOP[0x70]`:
   - bits 31:16: height, aligned to 16; halved for field pictures. Stock does
     not align the halved value (720 lines gives 360).
   - bits 15:0: width, aligned to 16.
6. `MC[0x980]` = width in MBs (the pitch).
7. Quantiser matrices (`LoadQuantizerMatrix@0x90d90`):
   - `VLD[0x104] = 0`.
   - `VLD[0x104]` = `0x100` (custom intra) | `0x200` (custom non-intra), or
     `0x400` when both are default.
   - Each custom matrix goes through the same port as the AVC scaling lists.
     For each of 16 words: `VLD[0x260] = 0x200 + off`, `VLD[0x264] = word`,
     `VLD[0x260] = 0x100 + off`. The intra matrix uses off `0x00..0x3c`, the
     non-intra matrix `0x40..0x7c`.
   - After the intra matrix: `VLD[0x104] = 0x100`. After the non-intra
     matrix: `VLD[0x104] = 0x200`.
   - The words are taken straight from the bitstream, so the order is
     **zigzag** (the same as V4L2), first coefficient in bits 31:24.
   - A matrix that was not transmitted is not loaded; the core uses its
     built-in default. Chroma matrices are never loaded (4:2:0).
8. `VLD[0x94] = 0x1ff`, `VLD[0x98] = 0x3ff` [? meaning].
9. Frame slots. Luma is given as `addr >> 9` and chroma as `addr >> 8`; chroma
   is passed separately for every slot:
   - slot 0: `MC[0x00]` / `MC[0x04]`
   - slot 1: `MC[0x08]` / `MC[0x0c]`
   - B output: `MC[0x9c]` / `MC[0xa0]`

   `MC[0x24]` selects the output: slot 0, slot 1, or 4 for the B output.
   Before them, `MC[0x220] = 0` (no PP output) and `MC[0xa60] = 0`.

   | Picture | Output | Other slot | `MC[0x18]` |
   | --- | --- | --- | --- |
   | I | slot t | = output | not written |
   | P | slot t | forward ref | 1 - t |
   | B | B slot | slot 0 = forward, slot 1 = backward | 0 |

   `MC[0x18]` is the slot of the forward reference [hardware]. The emulated
   traces only had t = 0, where it is 1; with 1 for t = 1 too, P pictures
   predicted from the picture being written and came out black.

   `t` alternates after every I/P picture **and** after every I/P field.
   - For the second field of a P frame, the other slot holds the forward
     reference of the first field if that field was P. If the first field
     was I, it holds the current frame.
   - No register tells the core "second field". `VLD[0x88]` bit 26 is the
     coded top_field_first, which is 0 in field pictures. How the core finds
     the opposite-parity field of the current frame is [?].
10. Constants:
    - `MC[0x920] = 0x01000000`
    - `PP[0x3c] = 0x10000000` (plain write)
11. Output write guard:
    - `MC[0x850] = (Y + 2 * W16 * H32) >> 4`
    - `MC[0x854] = Y >> 4`
    - `MC[0x858] = 1`
12. `MC[0x20] = 0`, `MC[0x24]` = output selector, `MC[0x208]` = W16,
    `MC[0x20c]` = H16 (frame height).
13. Start: `VLD[0x8c] = 0x004000ff` [? meaning of the low byte].
14. IRQ timeout 1000 ms, then wait for the IRQ.
15. Readback, used by stock only for logging and for locating the end of the
    picture in the input:
    - `MISC[0x08..0x24]`: CRCs [I]
    - `MC[0x28]` / `MC[0x2c]`: MB position [I]
    - `VLD[0xfc]`, `VLD[0xec]`, `VLD[0x114]`, `VLD[0x23c]`

    No error status is checked [C].

**Open driver** (`vdec_mpeg2_req_mt6765_if.c`):

- Follows the sequence above, with one OUTPUT buffer per picture (frame or
  field), slices only.
- Picks the first slice start code and appends `00 00 01 b7` in the padding
  so that the core stops [I].
- Keeps the stock slot alternation and the stock second-field P rule, and
  writes the forward slot to `MC[0x18]`. It
  finds the second field by tracking the held capture buffer (same buffer
  index and timestamp, opposite parity), not from top_field_first.
- Uses the V4L2 forward/backward timestamps otherwise. A missing reference
  falls back to the current buffer.
- Writes a guard of `[min(Y, C), max(Y + luma, C + luma / 2)]` instead of
  stock's `Y + 2 * luma`.
- Uses macroblock rows `2 * ceil(v / 32)` for interlaced sequences [I]. This
  differs from stock only when `v mod 32` is in 1..16, e.g. 720 lines.
- Is limited to 2048x1152 and 8704 MBs.
- Leaves out the stock re-write of MISC `0xc8/0xcc/0x178` and the
  `VLD[0xec]` set after the IRQ, which only support read-pointer recovery
  [I].

**MPEG-1** is supported by the core (`VLD[0x90]` bit 31, full-pel bits, the
MPEG-1 escape and stuffing syntax) [C]. However, `v4l2_ctrl_mpeg2_*` has no
way to say that a stream is MPEG-1 or to carry the full_pel flags. FFmpeg
sets `profile_and_level_indication = 0` even for MPEG-2 [I], so that field
cannot be used to tell them apart either. The driver therefore always
decodes with MPEG-2 syntax. MPEG-1 streams decode correctly only if they
use no coefficient escapes with |level| > 127, no MB stuffing and no
full-pel vectors, which is not generally true. Supporting MPEG-1 needs a
uAPI flag.

**Tested on hardware** through the Codec2 V4L2 component: progressive CIF
and 1080p and interlaced 576i streams (frame pictures with field DCT and
field prediction, I/P/B, I/P only) decode with every frame within the IDCT
accuracy MPEG-2 allows of FFmpeg's output (largest error 3, 66.8 dB or
better), after H.264 and HEVC decoding on the same core. That covers the
terminator, the guard range and the slot alternation. 1080p decodes at 30
frames per second into ByteBuffers, the detiling copy included.

The units of an MPEG-2 stream have to reach the core whole: a zero byte
before a start code may hold the last bits of a slice's final macroblock,
and with it dropped the core reads them from the next start code, misses
it, and decodes the next slice wrongly.

**Still untested:** field pictures (pairs, P second fields after I and P
first fields), which no available encoder produces, and missing-reference
behaviour.

## 6. Trace plan (stock firmware)

The stock HAL can log every register access it makes:

- Each register write or read is formatted with the block, the offset and the
  value, and written to a `FILE*` when one is set.
- For H.264, `h264_dec_init@0x4d7d0` checks the property `vendor.mtk.vdec.h264.log`.
  When it is `1`, it opens `/mnt/sdcard/mtklog/h264.internal.log.txt`, falling
  back to `/data/mtklog/h264.internal.log.txt`, and passes the stream to
  `Vdec_Drv_H264_open` as the trace file [C].
- HEVC has the same mechanism through `vendor.mtk.vdec.h265.log`, writing to
  `/mnt/sdcard/TID_<tid>_Handle_<handle>.h265.internal.log.txt` [C, strings].
- `vendor.mtk.vdec.drvdump=1` dumps the input bitstream to `/sdcard/vdump/`
  [C].

Capture procedure, on the stock ROM only, with root:

1. `setprop vendor.mtk.vdec.h264.log 1`, then create `/data/mtklog` and make
   it writable by the media codec service. Setting SELinux to permissive is
   probably needed.
2. Play these clips through the stock Codec2 AVC decoder, using any player
   app or a codec2 test binary if one is present:
   1. 1080p CAVLC baseline, single slice, I/P only.
   2. 720p CABAC main with B-frames.
   3. High profile with 8x8 transform and custom scaling matrices.
   4. A multi-slice stream.
   5. Interlaced PAFF and MBAFF.
   6. A stream with an error.
3. Also capture `dmesg` around each run (IRQ timing) and `/sys/kernel/debug/clk`
   (VDEC clock rate).

What the trace must settle:

1. **Multi-slice pictures.** Settled on hardware: one kick and one IRQ per
   picture (§3.9).
2. **Chroma address of references.** Confirm that only the luma address is
   programmed. Check what happens when luma and chroma are separate
   allocations (§3.11).
3. **Unknown constants.** The meaning and per-stream variation of
   `MC[0x90]`, `MC[0x768]`, `AVCVLD[0x2c8]` and `AVCVLD[0x84]`
   bit 23. Are they constant across profiles?
4. **Interlaced streams.** Settled: the reference-struct words `+0x20/+0x24`
   are the reference's coding (§3.8.1), and the field, PAFF and MBAFF
   conformance streams decode bit-exact on hardware.
5. **Error stream.** Values of `AVCVLD[0x284]` and `AVCVLD[0x2e4]`.
6. **Output format.** Dump one decoded frame from stock (`drvdump`/frame dump)
   to confirm byte-for-byte that the output matches MM21 detiling.
7. **IOMMU ports.** On the stock kernel, read `/proc/m4u` or the M4U debugfs
   during decode to see which larb1 ports VDEC traffic uses.
