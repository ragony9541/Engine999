def configure_graphics
  graphics.renderer = :rt
  graphics.resolution = [3840, 2160]
  graphics.dlss_quality = :quality
  graphics.dlss_model = :transformer
  graphics.rt_gi = true
  graphics.rt_denoise = true
  graphics.rt_ray_reconstruction = true
  graphics.rt_restir_di = true
  graphics.rt_restir_gi = true
  graphics.rt_bounces = 8
  graphics.frame_multiplier = 1
end
