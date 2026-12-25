# Licensing

This repository is a fork of [OpenGOAL](https://github.com/open-goal/jak-project), so it carries more than one licence.

| Part | Licence |
|---|---|
| OpenGOAL code (most of the repository) | ISC, see [LICENSE](LICENSE) |
| Code written by Filippo di Ciocchis (fildicio) for this port | Permission required, no commercial use, see [LICENSE-PORT](LICENSE-PORT) |
| `third-party/`, `scripts/switch/forwarder/`, `post_processing_fsr.*` (AMD) | their own licences, kept next to or inside the files |

This licence covers the author's **own work only**:

1. The files under "Author's work" below, completely.
2. The author's own changes and additions in every other file of this repository.
   The original code in those files keeps its own licence and copyright notice.

It does not cover the game, its data, artwork, logos or trademarks (including the
cover and icon pictures in `game/switch/`), nor code written by other contributors.

## Author's work
- `cmake/Deko3dShaders.cmake`
- `cmake/EmbedBinary.cmake`
- `cmake/toolchains/Switch.cmake`
- `common/util/FsLock.h`
- `common/util/dialogs_switch.cpp`
- `scripts/switch/debug/decode_relr.py`
- `decompiler/level_extractor/bcn_encode.cpp`
- `decompiler/level_extractor/bcn_encode.h`
- `scripts/switch/debug/dump_mod0.py`
- `game/graphics/deko3d_renderer/PipelineTable.h`
- `game/graphics/deko3d_renderer/dk_gl_census.cpp`
- `game/graphics/deko3d_renderer/dk_gl_census.h`
- `game/graphics/deko3d_renderer/dk_index_ring.h`
- `game/graphics/deko3d_renderer/dk_level_prep.h`
- `game/graphics/deko3d_renderer/dk_proto_vis.h`
- `game/graphics/deko3d_renderer/dk_ring.h`
- `game/graphics/deko3d_renderer/dk_state.h`
- `game/graphics/deko3d_renderer/dk_state_internal.h`
- `game/graphics/opengl_renderer/GfxDrawStats.h`
- `game/graphics/opengl_renderer/gl_time_split.h`
- `game/graphics/opengl_renderer/loader/GpuBufferPool.h`
- `game/graphics/opengl_renderer/loader/level_neighbors.h`
- `game/graphics/opengl_renderer/loader/loader_chunks.h`
- `game/graphics/opengl_renderer/loader/loader_request.h`
- `game/graphics/pipelines/dk_device_internal.h`
- `game/graphics/pipelines/dk_renderer.h`
- `game/graphics/pipelines/dk_upload_ring.h`
- `game/switch/boot_log.h`
- `game/switch/link_bases.h`
- `game/switch/log_buffer.h`
- `game/switch/log_paths.h`
- `game/switch/log_writer.h`
- `game/switch/net_log_host.h`
- `game/switch/platform.h`
- `game/switch/run_log.h`
- `game/switch/safe_stdout.h`
- `game/switch/thread_plan.h`
- `goalc/switch_jit_test.cpp`
- `scripts/switch/debug/nro2elf.py`
- `run-jak2-mac.command`
- `scripts/ai/check-bg.sh`
- `scripts/ai/check-dk.py`
- `scripts/ai/check-switch.sh`
- `scripts/ai/check-tail.sh`
- `scripts/ai/check_fr3_card.sh`
- `scripts/ai/fingerprint_nro.py`
- `scripts/ai/fr3_trailing.py`
- `scripts/ai/gen-gl-census.py`
- `scripts/ai/lookup_sym.py`
- `scripts/ai/pg2-convert-shader.py`
- `scripts/ai/review-pack.sh`
- `scripts/ai/walk_resolve.py`
- `scripts/ai/zrepro.c`
- `scripts/analyze-glt.py`
- `scripts/analyze-goal-crash.py`
- `scripts/build-switch.sh`
- `scripts/gen-dk-pipeline-table.py`
- `scripts/gen-gl-inventory.py`
- `scripts/prepare-sd-for-network-logging.sh`
- `scripts/setup-network-logging.sh`
- `scripts/switch/frame-receiver.py`
- `scripts/switch/make_core3_npdm.py`
- `scripts/switch/make_forwarder_nsp.sh`
- `scripts/switch/sd-sync.sh`
- `scripts/switch/wifi-test.sh`
- `switch-extractor-linux.sh`
- `switch-extractor-mac.command`
- `switch-extractor-windows.bat`
- `test/test_bug_fixes_195_200.cpp`
- `test/test_dk_buffer_pool.cpp`
- `test/test_dk_direct_replay.cpp`
- `test/test_dk_etie_fill.cpp`
- `test/test_dk_eye_replay.cpp`
- `test/test_dk_index_ring.cpp`
- `test/test_dk_ocean_common.cpp`
- `test/test_dk_ocean_texture.cpp`
- `test/test_dk_proto_vis.cpp`
- `test/test_dk_ring.cpp`
- `test/test_dk_sprite_replay.cpp`
- `test/test_dk_texture_pool.cpp`
- `test/test_dk_upload_ring.cpp`
- `test/test_kernel_format_tags.cpp`
- `test/test_sound_pause.cpp`
- `test/test_thread_plan.cpp`
- `tools/level_tools/merc_dump/main.cpp`
- `tools/switch/dk_probe/source/bench_fsh.glsl`
- `tools/switch/dk_probe/source/bench_vsh.glsl`
- `tools/switch/dk_probe/source/main.cpp`

## Author's work, and ISC (based on OpenGOAL code or on another project's interface)

Keep both notices when you reuse these files.

- `tools/switch/dk_probe/romfs/tfrag3.frag.dksh`
- `tools/switch/dk_probe/romfs/tfrag3.vert.dksh`
- `game/graphics/deko3d_renderer/DirectDk.cpp`
- `game/graphics/deko3d_renderer/DirectDk.h`
- `game/graphics/deko3d_renderer/EyeDk.cpp`
- `game/graphics/deko3d_renderer/EyeDk.h`
- `game/graphics/deko3d_renderer/HfragDk.cpp`
- `game/graphics/deko3d_renderer/HfragDk.h`
- `game/graphics/deko3d_renderer/MercDk.cpp`
- `game/graphics/deko3d_renderer/MercDk.h`
- `game/graphics/deko3d_renderer/ShrubDk.h`
- `game/graphics/deko3d_renderer/SkyDk.cpp`
- `game/graphics/deko3d_renderer/SkyDk.h`
- `game/graphics/deko3d_renderer/SpriteDk.cpp`
- `game/graphics/deko3d_renderer/SpriteDk.h`
- `game/graphics/deko3d_renderer/TieDk.h`
- `game/graphics/deko3d_renderer/dk_buffer_pool.h`
- `game/graphics/deko3d_renderer/dk_direct_record.cpp`
- `game/graphics/deko3d_renderer/dk_eye_record.cpp`
- `game/graphics/deko3d_renderer/dk_merc_record.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_common.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_common.h`
- `game/graphics/deko3d_renderer/dk_ocean_driver.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_driver.h`
- `game/graphics/deko3d_renderer/dk_ocean_flush.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_mid.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_mid.h`
- `game/graphics/deko3d_renderer/dk_ocean_near.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_near.h`
- `game/graphics/deko3d_renderer/dk_ocean_texture.cpp`
- `game/graphics/deko3d_renderer/dk_ocean_texture.h`
- `game/graphics/deko3d_renderer/dk_render_target.cpp`
- `game/graphics/deko3d_renderer/dk_render_target.h`
- `game/graphics/deko3d_renderer/dk_shrub_prep.h`
- `game/graphics/deko3d_renderer/dk_sprite_record.cpp`
- `game/graphics/deko3d_renderer/dk_state.cpp`
- `game/graphics/deko3d_renderer/dk_texture_pool.h`
- `game/graphics/deko3d_renderer/dk_tfrag_record.cpp`
- `game/graphics/deko3d_renderer/dk_tfrag_ubo.h`
- `game/graphics/deko3d_renderer/dk_tie3_prep.h`
- `game/graphics/deko3d_renderer/shaders/direct.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/direct.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/depth_cue.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/depth_cue.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/direct_basic.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/direct_basic.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/direct_basic_textured.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/direct_basic_textured.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/direct_basic_textured_fast.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/emerc.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/emerc.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/etie.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/etie.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/etie_base.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/etie_base.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/eye.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/eye.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_depth_copy.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_depth_copy.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_draw.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_draw.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_probe_downsample.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_probe_downsample.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_probe_on_grid.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/glow_probe_on_grid.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/merc2.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/merc2.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/shadow.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/shadow.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/shadow2.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/shadow2.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/simple_texture.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/simple_texture.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/slow_time.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/slow_time.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/solid_color.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/solid_color.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/sprite_distort.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/sprite_distort.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/tex_anim.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/tex_anim.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/tfrag3.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/tfrag3.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/etie.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/etie.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/etie_base.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/etie_base.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/eye.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/eye.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/hfrag.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/hfrag.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/hfrag_montage.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/hfrag_montage.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/merc2.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/merc2.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/ocean_common.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/ocean_common.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/ocean_mipmap.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/ocean_mipmap.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/ocean_texture.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/ocean_texture.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/shrub.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/shrub.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/splash.frag`
- `game/graphics/deko3d_renderer/shaders/splash.vert`
- `game/graphics/deko3d_renderer/shaders/sprite3.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/sprite3.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/sprite3_ez.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/sprite_lowres.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/sprite_lowres_comp.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/sprite_lowres_depth.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/tfrag3.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/tfrag3.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/tfrag3_no_tex.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/tfrag3_no_tex.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/tie_wind.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/tie_wind.vert.glsl`
- `game/graphics/opengl_renderer/gl_time_split.cpp`
- `game/switch/cubeb_shim.h`
- `game/switch/discord_rpc_stub.h`
- `game/switch/imgui_stub.h`
- `game/switch/sdl3_compat.h`
- `scripts/gen-dksh.py`
- `scripts/gen-gl-time-split.py`
- `scripts/gen-pipeline-table.py`
- `scripts/package-switch.sh`
- `scripts/switch/extractor_app.py`
- `test/test_dk_hfrag_replay.cpp`
- `test/test_dk_merc_replay.cpp`
- `test/test_dk_shrub_replay.cpp`
- `test/test_dk_tfrag_replay.cpp`
- `test/test_dk_tie_replay.cpp`
- `test/test_level_neighbors.cpp`
- `test/test_loader_chunks.cpp`

## Files that also contain other contributors' work

The author's part is under LICENSE-PORT. The parts by Mourad Dardakh (Pokeko) stay under the
licence they were contributed under (the project's ISC licence) unless they agree to a change.

- `game/graphics/deko3d_renderer/ShrubDk.cpp`
- `game/graphics/deko3d_renderer/TFragmentDk.cpp`
- `game/graphics/deko3d_renderer/TFragmentDk.h`
- `game/graphics/deko3d_renderer/TieDk.cpp`
- `game/graphics/deko3d_renderer/dk_texture_gpu.cpp`
- `game/graphics/deko3d_renderer/dk_texture_gpu.h`
- `game/graphics/deko3d_renderer/dkgl/dkgl_draw.cpp`
- `game/graphics/deko3d_renderer/dkgl/dkgl_frame.cpp`
- `game/graphics/deko3d_renderer/dkgl/dkgl_frame.h`
- `game/graphics/deko3d_renderer/dkgl/dkgl_gl_enums.h`
- `game/graphics/deko3d_renderer/dkgl/dkgl_glad.cpp`
- `game/graphics/deko3d_renderer/dkgl/dkgl_program.cpp`
- `game/graphics/deko3d_renderer/dkgl/dkgl_state.cpp`
- `game/graphics/deko3d_renderer/dkgl/dkgl_state.h`
- `game/graphics/deko3d_renderer/dkgl/dkgl_texture.cpp`
- `game/graphics/deko3d_renderer/dkgl/dkgl_uniform_table.inc`
- `game/graphics/deko3d_renderer/shaders/dkgl/generic.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/generic.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_common.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_common.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_envmap.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_envmap.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_envmap_haze.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_envmap_haze.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_texture.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_texture.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_texture_mipmap.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/dkgl/ocean_texture_mipmap.vert.glsl`
- `game/graphics/deko3d_renderer/shaders/pcrtc.frag.glsl`
- `game/graphics/deko3d_renderer/shaders/pcrtc.vert.glsl`
- `game/graphics/pipelines/dk_device.cpp`
- `game/graphics/pipelines/dk_device.h`
- `game/graphics/pipelines/dk_renderer.cpp`
- `game/switch/platform.cpp`
- `scripts/ai/dkgl_gen_shaders.py`
- `test/test_dkgl_shader_gen.cpp`
- `test/test_dkgl_state.cpp`
