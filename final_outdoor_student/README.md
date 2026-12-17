# Outdoor student starter

Implement your renderer in `src/StudentRenderer.cpp` and additional student-owned source/shader files. The supplied starter renders terrain and the camera frustum only. Complete the outdoor requirements in `../spec`.

The framework supplies cameras, terrain, firefly transforms and frustum testing, HDR output, and final Reinhard tone mapping with gamma correction. The student executable has no replay mode or benchmark report generation. Interactive FPS and frame-time display remain available.

Enable **GPU timings** in the information panel to show smoothed GPU milliseconds
per frame for the depth prepass and Hi-Z, shadows, instance culling, geometry,
lighting, and bloom. In split view the per-view pass times are summed across both
views. Geometry is also broken down into terrain, scene meshes, and fireflies;
these subpass times are included in the geometry total. Queries are collected
asynchronously; unavailable samples are skipped
rather than waiting for the GPU. Intervals can include GPU idle time waiting for
work. They do not include every render operation, CPU time, or presentation, and
enabling timing adds some overhead.

Build from this directory:

```powershell
cmake -S builder -B build -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build --config Release
```

Run the interactive application without arguments:

```powershell
.\build\Release\CG2026.exe
```

Run with `--player_only` to fill the window with the player view:

```powershell
.\build\Release\CG2026.exe --player_only
```

For a hidden 19-frame startup/resize smoke run:

```powershell
.\build\Release\CG2026.exe --smoke-test
```

Add `--player_only` to the smoke command to exercise the full-window layout. The smoke run checks startup, resize, and OpenGL errors with GPU timings enabled.

The separate instructor project, `../final_outdoor`, retains profiling support. This student framework intentionally differs from the instructor protected-file manifest. Running `../scripts/benchmark.py --official` on this directory replaces protected framework files with instructor copies and restores profiling support. Keep the student handout separate from that grading operation.
