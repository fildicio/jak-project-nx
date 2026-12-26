#pragma once

/*
 * @file dk_device_internal.h
 * deko3d migration Phase 2.3 (T22a, AI-assisted): dk-TU internals pass-throughs.
 *
 * Unlike dk_device.h (the public, deko3d-free interface that dk_renderer.cpp talks
 * to), this file is deko3d-INTERNAL: it is only ever included from code already
 * inside #if defined(__SWITCH__), so it is explicitly ALLOWED to include
 * <deko3d.h> and to surface the raw deko3d handles (DkDevice / DkQueue /
 * DkCmdBuf / DkCmdList / DkGpuAddr) plus the upload staging pointers and the
 * upload command-region offsets. T22b/T22c (the P2.3 dk_texture_gpu store) build
 * on these; nothing outside __SWITCH__-guarded code should include this file.
 */

#if defined(__SWITCH__)

#include <deko3d.h>  // DkDevice/Queue/CmdBuf/CmdList/GpuAddr; uint8_t/uint32_t come in via <stdint.h>

namespace dkdev {

//! device/queue/cmd-buf handles, mirrored 1:1 from dk_device.cpp module state
//! (s_dev / s_queue / s_cmd) so a P2.3 consumer can touch the GPU directly.
DkDevice device_handle();
DkQueue queue_handle();
DkCmdBuf cmd_handle();

//! CPU + GPU pointers to the current 2 MB upload staging slot in s_dataMem. FIX 186: it changes
//! after every submit_upload_cmds(), so ask again for each upload.
uint8_t* staging_cpu();
DkGpuAddr staging_gpu();

//! CPU pointer to the start of the data memblock (s_dataMem).
uint8_t* data_cpu();

//! The current upload slot's command region: byte offset and size in the data memblock, distinct
//! from the per-frame cmd slices that present_frame owns. Changes like staging_cpu().
uint32_t upload_cmd_off();
uint32_t upload_cmd_size();

//! Submit `list` to the upload queue. Render-thread only. FIX 186: does NOT wait for the copy; it
//! is finished before the next frame is submitted (present_frame), so frames may sample it.
//! T51: false when the GPU stopped answering (waits are at most 1 s; uploads then stay off).
bool submit_upload_cmds(DkCmdList list);

// T22b: P2.3 texture-pool accessors. desc_off()/desc_slot_stride() expose the
// descriptor-region base (kOffDesc) and the per-slot stride (DK_IMAGE_DESCRIPTOR_ALIGNMENT)
// so dk_texture_gpu.cpp places each live texture's DkImageDescriptor at
// (desc_off() + 0x100 + i * desc_slot_stride()) without hard-coding the offset.
// data_mem() exposes the data DkMemBlock as a handle (AddMemory needs the memblock, not
// just a CPU pointer) for the buffer->image upload.
uint32_t desc_off();
uint32_t desc_slot_stride();
DkMemBlock data_mem();

// T33b: tfrag3 shader pair loaded by T33a (valid only when
// tfrag3_shaders_loaded() returns true -- copies, not references).
DkShader tfrag3_vsh();
DkShader tfrag3_fsh();
bool tfrag3_fsh_opaque(DkShader* out);  // FIX 203: false = not loaded
bool tfrag3_shaders_loaded();
// T72 (AI-assisted): SHRUB shader pair, loaded right after tfrag3 in the same code memblock.
DkShader shrub_vsh();
DkShader shrub_fsh();
bool shrub_fsh_opaque(DkShader* out);  // Jak X: false = not loaded
bool shrub_shaders_loaded();
// T77 (AI-assisted): ETIE pair (tie envmap shine), loaded right after shrub.
DkShader etie_vsh();
DkShader etie_fsh();
bool etie_shaders_loaded();
DkShader etie_base_vsh();  // T97: tie envmap BASE pass (GL Tie3.cpp ETIE_BASE)
DkShader etie_base_fsh();
bool etie_base_shaders_loaded();
// T78: merc2 pair (characters).
DkShader merc_vsh();
DkShader merc_fsh();
bool merc_shaders_loaded();
// T79: sprite3 pair (particles, HUD sprites).
DkShader sprite_vsh();
DkShader sprite_fsh();
bool sprite_shaders_loaded();
// #17 (AI-assisted): early-Z sprite fragment shader (only for draws without depth write).
bool sprite_fsh_early(DkShader* out);
// FIX 177 (AI-assisted): 540p particle layer: full-screen vertex, depth copy, blend back.
struct SpriteLowresShaders {
  DkShader vsh, depth_fsh, comp_fsh;
};
bool sprite_lowres_shaders(SpriteLowresShaders* out);
// T80: direct pair (menus, HUD text, subtitles).
DkShader direct_vsh();
DkShader direct_fsh();
bool direct_shaders_loaded();
// T82: eye pair + rebinding the frame colour/depth target after an offscreen pass.
DkShader eye_vsh();
DkShader eye_fsh();
bool eye_shaders_loaded();

// T95 (AI-assisted): ocean pairs (body flush + texture generation).
DkShader ocean_common_vsh();
DkShader ocean_common_fsh();
bool ocean_common_shaders_loaded();
DkShader ocean_tex_vsh();
DkShader ocean_tex_fsh();
bool ocean_tex_shaders_loaded();
// FIX 112: ocean mipmap pair (per-frame ocean-texture mip chain).
DkShader ocean_mip_vsh();
DkShader ocean_mip_fsh();
bool ocean_mip_shaders_loaded();
// T113 (AI-assisted): hfrag pairs (distant mountains + the wang montage pass).
DkShader hfrag_vsh();
DkShader hfrag_fsh();
bool hfrag_shaders_loaded();
DkShader hfrag_montage_vsh();
DkShader hfrag_montage_fsh();
bool hfrag_montage_shaders_loaded();
void rebind_frame_target();
// T112 (AI-assisted): 2D-engine copy of the current frame colour image into `dst` (dkgl's
// glBlitFramebuffer for DepthCue). Full barrier before (3D writes done) and after (image
// cache invalidated before the copy is sampled). `flags` = DkBlitFlag_FilterNearest or DkBlitFlag_FilterLinear.
void blit_frame_to(const DkImageView* dst, const DkImageRect* src_rect, const DkImageRect* dst_rect,
                   uint32_t flags);
// DKGL_TODO §7.0 C (AI-assisted): same, but reads the image presented LAST frame. GL's
// render_fb keeps last frame until jak2 BlitDisplays (bucket 3) copies + clears it; the dk
// frame image is already cleared then. Falls back to blit_frame_to before the first present.
void blit_prev_frame_to(const DkImageView* dst, const DkImageRect* src_rect,
                        const DkImageRect* dst_rect, uint32_t flags);
// §7.2 half-res sky (AI-assisted): the reverse of blit_frame_to -- 2D-engine copy of an
// offscreen dkgl image INTO the current frame colour image (the sky composite). Same
// barrier pair as blit_frame_to (3D writes -> 2D blit -> image cache invalidated).
void blit_to_frame(const DkImageView* src, const DkImageRect* src_rect,
                   const DkImageRect* dst_rect, uint32_t flags);

// T34b: sampler descriptor set written at init by T34a.
// GPU addr = data-pool base + sampler_set_off(); samplerId for
// dkMakeTextureHandle indexes [0, sampler_set_count()).
uint32_t sampler_set_off();
uint32_t sampler_set_count();

}  // namespace dkdev

#endif  // __SWITCH__