-- Xiaomi Pad 5 (nabu / SM8150 / Adreno 640) Gamescope performance profile:
--   * Disable speculative pre-upscaling pass (saves ~0.44 ms/frame on Adreno 640)
--   * Disable Steam Deck OLED mura compensation plane (nabu uses an IPS LCD)
--   * Disable DRM 3D-LUT/shaper colorops on SDR internal display
gamescope.convars.upscale_preemptive.value = false
gamescope.convars.paint_mura_plane.value = false
gamescope.convars.drm_output_luts.value = false
gamescope.convars.drm_plane_luts.value = false
