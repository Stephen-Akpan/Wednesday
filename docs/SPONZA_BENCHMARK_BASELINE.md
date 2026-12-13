# Sponza Release Benchmark Baseline

## Method

Run the Release renderer with a locally supplied Sponza GLB, 20 warm-up
frames, 100 measured frames, one worker, and the default 1280 x 720 window:

```powershell
C:\wednesday-render-build\Release\wednesday.exe render `
  .\tests\fixtures\sponza.glb `
  --backend d3d12 --frames 120 --workers 1 `
  --benchmark --warmup-frames 20
```

Replace `d3d12` with `vulkan` for the second backend. CPU submission timing
starts before scene submission and ends before `Present`; it therefore excludes
VSync waiting. Geometry, texture, and instance payloads describe CPU data passed
to Diligent rather than driver staging or GPU residency. The Sponza asset is
not distributed in this repository; use only a copy whose license permits your
use.

## Recorded environment

- System: Dell Inspiron 7373, Windows 11 Home 64-bit, build 22621
- CPU: Intel Core i7-8550U, 4 cores / 8 logical processors
- GPU: Intel UHD Graphics 620
- Graphics driver: 27.20.100.9664
- Vulkan API/driver: 1.2.177 / 0.402.1472
- Build: MSVC Release
- Scene: `tests/fixtures/sponza.glb`
- Window: 1280 x 720
- Frames: 120 total, 20 warm-up, 100 measured
- Worker count: 1

## Results

| Backend | Preparation | CPU submission total | CPU submission average | Geometry payload | Texture payload | Instance payload |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| D3D12 | 50,435 us | 19,852 us | 198.520 us/frame | 9,307,076 bytes | 285,212,744 bytes | 410,000 bytes |
| Vulkan | 39,231 us | 15,095 us | 150.950 us/frame | 9,307,076 bytes | 285,212,744 bytes | 410,000 bytes |

Both runs reported 25 batches, 2,500 measured indexed draws, 2,500 measured
instances, and zero shadow draws because the benchmark CLI does not enable a
shadow-casting light. The fixed payload totals are part of the repeatable
integration assertions; timing values are environment-specific observations,
not performance promises.
