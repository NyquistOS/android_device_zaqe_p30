# MT6765 VDEC: open driver plan

This plan builds on the reverse-engineering notes in
[vdec-mt6765.md](vdec-mt6765.md); the section numbers (§) below refer to that
file. The goal is H.264, then HEVC, decoded in hardware through:

- an upstream-style V4L2 stateless driver that first runs on the MediaTek 6.6
  kernel and later on the Android Common Kernel;
- the AOSP Codec2 V4L2 components on top.

## 1. Where the driver goes: mtk-vcodec, not a new driver

MT6765 VDEC is the MT8173-generation core. It has the same blocks, the same
MISC registers and the same IRQ handshake as upstream MT8173 (§2.1, §2.3). The
only difference is that no VPU or SCP microcontroller runs the codec logic.
Upstream `drivers/media/platform/mediatek/vcodec` already provides almost
everything else:

- the m2m/request plumbing (`mtk_vcodec_dec_stateless.c`);
- the H.264 helpers in `vdec_h264_req_common.c`;
- an IRQ handler that matches our hardware.

It also already has one backend that touches registers directly
(`vdec_vp8_if.c`).

The plan is to add MT6765 as a new **pure single-core, stateless, firmware-less**
platform.

| Piece | Change |
|---|---|
| `common/mtk_vcodec_fw.{c,h}` | Add a third firmware type, `NONE`, in a new file `common/mtk_vcodec_fw_none.c`. `load_firmware` returns 0 and `get_vdec_capa` returns a capability word taken from pdata. The `ipi_*` and `map_dm_addr` hooks return `-ENODEV`. Probe selects it when the DT node has neither `mediatek,vpu` nor `mediatek,scp` **and** the pdata asks for it. |
| `decoder/mtk_vcodec_dec_drv.h` | Extend `mtk_vcodec_dec_pdata` with two fields. `fw_type` (or a flag such as `no_fw`). `is_hw_active` as an optional hook: on MT6765 the VDEC clock-gate status bit is bit 12 and inverted (§2.3). |
| `decoder/mtk_vcodec_dec_drv.c` | Add an `of_device_id` entry for `mediatek,mt6765-vcodec-dec` pointing to `mtk_vdec_6765_pdata`. Read the register blocks by name (§3). |
| `decoder/mtk_vcodec_dec_stateless.c` | Add `mtk_vdec_6765_pdata`. It reuses the MT8183 controls and vb2 ops. `uses_stateless_api = true`, `hw_arch = MTK_VDEC_PURE_SINGLE_CORE`, `is_subdev_supported = false`. The capability word is `H264_SLICE \| MM21 \| 4K_DISABLED`. |
| `decoder/vdec_drv_if.c` | For `V4L2_PIX_FMT_H264_SLICE` on a firmware-less pure single core, select `vdec_h264_req_mt6765_if`. |
| **new** `decoder/vdec/vdec_h264_req_mt6765_if.c` | The H.264 backend. It programs the registers in §3 directly. |
| **new** `decoder/vdec/vdec_mt6765_hw.{c,h}` | Register definitions, reset, VLD/barrel-shifter helpers, IRQ wait, CRC and error read. HEVC and MPEG-2 will share these. |
| `Makefile` / Kconfig | Build the new files into `mtk-vcodec-dec`. It is built as a module (`CONFIG_VIDEO_MEDIATEK_VCODEC=m`). |

Points to watch in the common code:

- `mtk_vcodec_dec_enable_hardware()` loads "racing info" only when
  `IS_VDEC_INNER_RACING(dec_capability)`. That must stay off, because MISC 0x100
  is the break register here (§2.2).
- `mtk_vcodec_dec_pw_on/off` already handles clocks and runtime PM through
  `mtk_vcodec_init_dec_clk()` and the clock names in DT.
- Codec select (`GCON[0x20] = 2`, `GCON[0x10] = 1`) is not part of upstream.
  Add it as a small pdata hook called from `enable_hardware`, or do it in the
  backend before each picture. VENC on MT6765 is also unsupported upstream, so
  for now nothing else contends for the codec select. A later VENC driver must
  share a lock (for example a mutex in a tiny shared `vcodecsys` helper, or a
  regmap on the GCON syscon).

### 1.1 Device tree (MTK 6.6 kernel first)

As written in `arch/arm64/boot/dts/mediatek/mt6765.dts` of
`android_kernel_zaqe_mt6765-modules`, replacing the stock `vdec@17040000`
node:

```dts
vcodec_dec: video-codec@17040000 {
	compatible = "mediatek,mt6765-vcodec-dec";
	reg = <0 0x17045000 0 0x1000>,	/* MISC */
	      <0 0x17040000 0 0x800>,	/* VLD */
	      <0 0x17040800 0 0x800>,	/* VLD_TOP */
	      <0 0x17041000 0 0x1000>,	/* MC */
	      <0 0x17042000 0 0x1000>,	/* AVC_VLD */
	      <0 0x17043000 0 0x1000>,	/* AVC_MV */
	      <0 0x17044000 0 0x1000>,	/* PP */
	      <0 0x17048000 0 0x1000>;	/* HEVC_VLD */
	reg-names = "misc", "ld", "top", "cm", "ad", "av", "pp", "hevc";
	interrupts = <GIC_SPI 233 IRQ_TYPE_LEVEL_HIGH 0>;
	mediatek,vdecsys = <&vcodecsys>;
	clocks = <&vcodecsys CLK_VENC_SET0_LARB>,
		 <&vcodecsys CLK_VENC_SET1_VENC>,
		 <&vcodecsys CLK_VENC_SET3_VDEC>;
	clock-names = "larb", "venc", "vdec";
	power-domains = <&scpsys MT6765_POWER_DOMAIN_VCODEC>;
	mediatek,larbs = <&smi_larb1>;
	iommus = <&iommu M4U_PORT_VENC_RCPU>, ... all eleven larb1 ports ...;
};
```

Notes on this node:

- The upstream register names are used; `"hevc"` is new (index
  `VDEC_HEVC_VLD`). The probe now maps every named block it knows and
  requires the count to match `reg`, so cores without some blocks need no
  placeholder entries.
- `vcodecsys` is already `"syscon"` in the BSP DT, so it serves as the
  `mediatek,vdecsys` regmap; the clock driver keeps using it as well.
- `mtk_vcodec_init_dec_clk()` takes whatever `clock-names` lists and enables
  them all; the names only need to be unique.
- The VCODEC power domain is a subdomain of DIS in the scpsys driver, so the
  MM bus comes up with it.
- The BSP IOMMU (`mediatek,mt6765-m4u`) does not link clients to their SMI
  larb, unlike upstream `mtk_iommu`. The firmware-less probe therefore links
  the larbs in `mediatek,larbs` itself (`DL_FLAG_PM_RUNTIME`), so runtime
  resume of the decoder powers larb1 and with it the port configuration.
  All eleven larb1 ports are listed so that every VCODEC read and write is
  translated; which of them the decoder actually uses is not known (the
  stock node lists ten, sharing them with the encoder).
- The stock `venc_gcon` node stays: the SPM idle checks read its base. It is
  no longer bound by any driver.
- Stock `videocodec` and the BSP `mtk-vcodec`/`mtk-vcu` modules are
  disabled in `mt6765_overlay.config` and dropped from the Kleaf module
  lists, so nothing else claims IRQ 233 or ships a second
  `mtk-vcodec-common.ko`.

### 1.2 Moving to the Android Common Kernel

For the ACK, the following must also be upstream or in our vendor modules for
MT6765:

- SMI larb/common;
- the M4U (IOMMU) driver;
- the scpsys power domain `VCODEC`.

The VCODECSYS clocks (`clk-mt6765-vcodec.c`) are already upstream. The decoder
driver itself relies only on upstream interfaces (`mtk_smi_larb`, the iommu DMA
API, genpd, CCF), so nothing in it is BSP-specific.

## 2. V4L2 interface

**OUTPUT (bitstream) queue**:

- `V4L2_PIX_FMT_H264_SLICE` and, later, `V4L2_PIX_FMT_HEVC_SLICE`.
- One buffer holds one picture: all its slices with Annex-B start codes, or a
  field pair.
- Driver-side sizing: 64-byte-aligned start; the plane size is reserved with at
  least 0x200 bytes of padding so that the driver can append the AUD
  terminator (§3.4).

**Controls (H.264)** are the same set as MT8183:

| Control | Setting |
|---|---|
| `V4L2_CID_STATELESS_H264_SPS`, `_PPS`, `_SCALING_MATRIX`, `_DECODE_PARAMS` | required per request |
| `V4L2_CID_STATELESS_H264_DECODE_MODE` | `FRAME_BASED` only |
| `V4L2_CID_STATELESS_H264_START_CODE` | `ANNEX_B` only |
| `V4L2_CID_MPEG_VIDEO_H264_PROFILE` | Baseline (minus FMO/ASO), Constrained Baseline, Main, High |
| `V4L2_CID_MPEG_VIDEO_H264_LEVEL` | up to 4.1 |

`SLICE_PARAMS` and `PRED_WEIGHTS` are not needed. The hardware parses
ref-list modification and the prediction weights itself (§3.7). It also parses
all slice headers after the first (§3.9).

**Per-picture header handling.** Kernel side, using the HW barrel shifter;
there is no CPU bit reader.

1. Point the VLD at the first slice NAL (§3.4) and read its header with the HW
   ue/se registers (§3.5), up to `num_ref_idx_active_override`. The parse uses
   the SPS/PPS from the controls. Check `frame_num`, `idr_pic_id` and the field
   flags against `DECODE_PARAMS`.
2. Program the SPS/PPS/slice registers, the scaling lists and the initial
   P/B0/B1 lists. The lists come from `v4l2_h264_init_reflist_builder()`,
   `v4l2_h264_build_p_ref_list()` and `v4l2_h264_build_b_ref_lists()`.
3. Trigger the HW modification (`AVCVLD[0x22c]`). Then, if the PPS/slice type
   requires it, trigger pred-weight parsing (`AVCVLD[0x230]`).
4. Skip `dec_ref_pic_marking()`. It is either read through the shifter or
   skipped with `DECODE_PARAMS.dec_ref_pic_marking_bit_size`. Then read
   `cabac_init_idc`, `slice_qp_delta` and the deblocking fields.
5. Run the DecStart sequence (§3.8), wait for the IRQ, then check
   `AVCVLD[0x278]` bit 31 and the error registers (§3.10).

This requires about 25 MMIO reads per picture and no copy of the bitstream.

**CAPTURE (frame) queue**:

- `V4L2_PIX_FMT_MM21`: 16x32 luma tiles and 16x16 CbCr tiles, two planes,
  luma pitch `align(W, 16)`, height aligned to 32 (§3.11).
- Problem: reference pictures are programmed by luma address only, and the HW
  [I] finds their chroma at a global `Coff` (`MC[0x55c]`). The driver therefore
  needs a fixed chroma offset for all capture buffers of a stream. In order of
  preference:
  1. **DMABUF import where both planes are the same dma-buf** (what is
     implemented, and what the Codec2 backend does). vb2 gives both planes
     the same IOVA, since `data_offset` is not honoured on CAPTURE; when the
     driver sees that, it puts chroma at luma + `sizeimage[0]` and checks
     that the buffer holds both planes. Two separate planes still work as
     long as their distance is the same for every buffer of the stream.
  2. **MMAP.** Allocate one contiguous buffer per frame inside the driver and
     expose the planes as offsets in it. This needs a single-plane
     ("contiguous") variant of MM21, which means proposing a new fourcc
     upstream, or always reporting `num_planes = 2` with a shared allocation.
  3. If the trace shows per-reference chroma registers (§6 item 2 of the
     notes), none of this is needed.
- DPB size: 16 references plus 1 current picture. The driver allocates 17 MV
  buffers (§3.11) per stream at `STREAMON`, sized from the SPS, and keeps them
  indexed by capture buffer index. MV buffers follow their picture: a
  reference's co-located MV buffer is the one that was written when that
  capture buffer was decoded.
- Capture buffers must be large enough for `align(W, 16) * align(H, 32) * 3/2`.
  The `min_buffers` hint is DPB plus 2.

## 3. Memory and IOMMU

Allocations, all with the DMA API on the VDEC device:

| Buffer | Lifetime | Allocation |
|---|---|---|
| MV buffers, x17 | Per stream | `dma_alloc_attrs`, size `(W/16)*(H/16)*64 + 512`, aligned to 4K |
| Row buffer A | Per instance | 0xf000, aligned to 2K |
| Row buffer B | Per instance | 0x1e000, aligned to 2K |
| VLD work buffer (`VLDTOP[0x28]`) | Per instance | 0x8000, aligned to 1K |

- **Bitstream.** Use the OUTPUT vb2 buffer in place. The driver writes the
  5-byte AUD after `bytesused` (the buffer is mapped write-combined), so the
  plane size must leave room for it. There is no bounce copy unless the
  alignment is wrong.
- **IOVA must fit in 32 bits.** Several registers take shifted 32-bit values
  (§2.4). Set `dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32))` for the
  decoder device. The stock 34-bit mask is for VENC.
- **Range guards.** Program `MISC[0x3c..0x40]` and `MISC[0x54..0x58]` with
  the min/max IOVA of the capture and MV pools, or open them fully
  (0..0xffffffff) until verified. They produce `MISC[0x6c]` error bits, not
  faults.
- **Cache.** Codec buffers are coherent/WC through vb2-dma-contig. Nothing is
  CPU-accessed except the AUD append and the header parse, and the parse is
  done by the HW.
- **SMI.** The larb1 `mtk_smi_larb_get` reference is taken through
  `mediatek,larbs` and runtime PM, as on MT8183.

## 4. Userspace: Codec2

The state of `external/v4l2_codec2` (Lineage fork):

- It is a **stateful-only** client. It drives `V4L2Decoder` through
  `VIDIOC_DECODER_CMD` and source-change events, and has no Request API usage.
  Its V4L2 format tables already know `H264_SLICE`/`VP8_FRAME`/`VP9_FRAME` and
  `MM21`/`MT21C`.
- `Fourcc.cpp` maps `MM21` and `MT21C` to `VideoPixelFormat::NV12`. It assumes
  that the consumer (ChromeOS ARC++ with MediaTek's gralloc and display) can
  read the tiled layout. **That is not true here.** PowerVR GE8320 and the
  open display stack cannot read MM21, so a conversion step is **required**.

Work items:

1. **Stateless backend.** Add `V4L2StatelessDecoder`, implementing
   `components/VideoDecoder`, next to `v4l2/V4L2Decoder.cpp`. It needs:
   - an H.264 parser and DPB/POC logic that fill the V4L2 SPS/PPS/
     scaling/decode_params controls;
   - Request API handling: `MEDIA_IOC_REQUEST_ALLOC`, per-request controls, and
     queueing with `request_fd`.

   Two candidates for the codec logic (both BSD-compatible):
   - Port Chromium's `media/gpu/v4l2/legacy/v4l2_video_decoder_backend_stateless`
     and `H264Decoder`/`H265Decoder` with the V4L2 delegates.
     `v4l2_codec2` already derives from Chromium code, and its `V4L2Device`
     shares the lineage.
   - A smaller custom DPB manager over a minimal parser, modelled on GStreamer's
     `gstv4l2codech264dec` (LGPL, so use it as a reference only).
2. **MM21 to NV12 conversion.** `common/` already links `libyuv_static`, and
   AOSP's libyuv has `MM21ToNV12`/`MM21ToI420` with NEON detile rows.
   - Allocate the capture pool as a private MM21 pool through gralloc
     (`HAL_PIXEL_FORMAT_YCBCR_420_888` or BLOB, with stride `align(W, 16)` and
     height `align(H, 32)`).
   - On output, convert into the client's NV12 `C2GraphicBlock`.
   - Cost estimate [I]: at 1080p the detile is about 3 MB in and 3 MB out per
     frame. On a Cortex-A53 at 2.3 GHz this should take 2-4 ms, which is
     acceptable for 1080p30.
   - Later, offload the conversion to the MDP (MT6765 MDP RDMA reads MTK block
     formats natively, but there is no open MDP driver for MT6765 yet) or to a
     GLES shader.
3. **Component registration.** Add `c2.v4l2.avc.decoder` (and later
   `hevc`) to `media_codecs_c2.xml` in the device tree, with limits from §3.11
   (1080p30 performance point, 4K maximum). Keep the software decoders as
   fallback with lower ranks.
4. **SELinux and ueventd.** Give the codec2 HAL access to `/dev/video*` and
   `/dev/media*` for the decoder node.

## 5. Order of work

1. **Trace on stock** (notes §6). Run this before writing much code. It settles
   the multi-slice model, the per-reference chroma question and the unknown
   constants. It needs only `setprop` and root on stock.
2. **Kernel probe and power.** DT node, firmware-less fw type, pdata,
   clocks/PD/IRQ/IOMMU.
   - Smoke test: reset sequence, then a read of `MISC`/`VLD` idle bits.
   - Test the VLD fetch and HW ue/se reads on a known SPS NAL, comparing with a
     CPU parse.
3. **H.264 intra.** Decode a single IDR picture.
   - Compare `MISC[0x0c..0x24]` CRCs and the detiled output with ffmpeg.
   - Test tool: `v4l2-ctl` cannot drive stateless decoders. Use GStreamer
     `v4l2slh264dec` or `fluster` with `GStreamer-H.264-V4L2SL` on a
     Linux/postmarketOS userspace, or a small C test that feeds pre-built
     controls. Build it as a static arm64 binary and push it to the NyquistOS
     device only.
4. **H.264 P/B.** P and B lists, MV buffers, and the direct modes. Run the
   JVT conformance suite through fluster (CAVLC, CABAC, multi-slice, weighted
   prediction, 8x8 transform, scaling matrices).
5. **Interlaced.** PAFF/MBAFF field handling.
6. **Codec2 stateless backend plus MM21 detile.** Enable `c2.v4l2.avc.decoder`
   and test playback, CTS `MediaCodec` decoder tests and the
   `android.mediav2` suites.
7. **HEVC.** Same structure, sharing the shifter and VLD helpers.
8. **MPEG-2** (cheap, upstream API exists). MPEG-4/H.263/VC-1 stay in software
   because V4L2 has no stateless API for them.
9. **Upstream.** Split the series (fw-none, pdata hook, binding, backend), then
   move to the ACK once larb/M4U/PD for MT6765 are available.

## 6. Risks

- Multi-slice handling (§3.9). If the HW needs a kick per slice, switch to
  `SLICE_BASED` and add `SLICE_PARAMS`/`PRED_WEIGHTS`. The backend structure
  stays the same.
- Reference chroma addressing (§2 above).
- Codec select shared with a future VENC driver.
- Unknown magic constants (`AVCVLD[0x2c8]`, `MC[0x90]`, `MC[0x768]`). The
  driver copies the stock values until the trace shows how they vary.
- Thermal and DVFS: the stock driver raises the MM clock to 320 MHz for
  1080p30. Upstream has no mmdvfs for MT6765, so check the throughput at the
  default `mm_sel` rate.
