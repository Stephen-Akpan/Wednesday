# Sponza Verification and Benchmark Baseline Design

## Public API and dependencies

- Add a `TestApp --verify-sponza-output` mode that requires a captured Sponza
  frame. It uses the existing BMP capture reader and reports explicit pixel
  thresholds for visible scene coverage, material variation, and shadow
  coverage.
- Keep the benchmark API unchanged. The CLI continues to return the existing
  engine-owned `RendererBenchmark` metrics.
- Add a documented, repeatable Release benchmark procedure for Sponza on
  D3D12 and Vulkan. Record backend, build configuration, GPU, driver, asset,
  frame count, and warm-up count alongside measured output.

## Ownership and lifetime

- Pixel verification remains a TestApp-side diagnostic and does not add
  renderer resources or ownership.
- Benchmark metrics remain accumulated by the renderer owner thread and
  printed by the CLI. No persistent benchmark database or serialization format
  is introduced.

## Serialization impact

No `.scene.json`, `.wproj`, or asset-format changes.

## Verification

- Capture the corridor camera view of Sponza with a shadow-casting directional
  light on D3D12 and Vulkan.
- Validate non-empty scene coverage, broad luminance/color variation, visible
  shadow pixels, and bounded capture dimensions.
- Use thresholds derived from both backend captures, with enough tolerance for
  backend-specific sampling but not enough to accept a blank or malformed
  frame.
- Add D3D12/Vulkan CTest integrations that run the existing 20-frame
  benchmark and assert stable draw, instance, batch, upload, and measured-frame
  metrics.
- Run the representative benchmark on both available backends and record the
  results in the renderer documentation.

The Sponza verifier uses quantized color diversity, material-tone populations,
and shadow-map footprint thresholds calibrated against both backends. The
benchmark baseline records fixed resource metrics and environment-specific CPU
timings without asserting a performance threshold.
