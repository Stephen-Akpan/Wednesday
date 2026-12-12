# Environment-map reflections

## Public API and dependencies

- Add an optional environment-map path to the engine-owned clear-frame and
  interactive renderer options. TestApp exposes it as `--environment-map`.
- Load Radiance RGBE `.hdr` equirectangular images to linear floating-point RGB
  with the existing stb image implementation. Reject unsupported formats,
  invalid dimensions, malformed data, and non-finite or negative radiance
  with explicit diagnostics; add no image-decoder dependency.
- Upload an RGBA32-float 2D texture with generated mip levels. The scene
  pipeline samples it as a lat-long environment for metallic specular
  reflections and a coarse diffuse ambient approximation.
- Keep Diligent types private to `Renderer.cpp`; environment maps do not alter
  scene or project serialization.

## Ownership and lifetime

- Decode the selected map into temporary CPU-owned data before GPU resource
  creation. The renderer owns the environment texture, generated mip chain,
  SRV, and sampler for one renderer invocation.
- Create, generate mips, bind, and release GPU resources on the renderer owner
  thread. The environment is shared by the scene's material bindings and is
  released before the device.
- Preserve existing direct lighting and shadow behavior when no map is
  selected.

## Limitations for this first slice

- Supports Radiance `.hdr` equirectangular input only; EXR, cubemaps, and
  automatic orientation controls are out of scope.
- Roughness selects a generated low-pass mip level. This demonstrates
  environment reflections, but is not a GGX-prefiltered specular IBL solution
  and does not include a BRDF integration LUT.

## Verification

- Build the optional renderer and TestApp in Debug and Release.
- Add bounded D3D12 and Vulkan integration runs using the downloaded
  `studio_small_09_2k.hdr` fixture; verify map decoding, GPU texture/mip
  creation, shader-resource binding, and successful scene submission.
- Keep the default headless CTest suite independent of the renderer and HDR
  fixture. Manually inspect the TestApp result on the Katana or Sponza scene
  before tuning reflection intensity or adding prefiltered IBL.
