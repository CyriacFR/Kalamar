# OpenGL command replay experiment

This standalone Linux test exercises the runtime's command structures and shader reflection without a game build.
It does not register a renderer, change the Vulkan path, or require a game dump. The three small GLSL programs
are written for this test. The runner compiles them and the C tests in a temporary directory.

## Run

Use a Linux desktop or WSLg with Clang, Bash, glslc, SDL3, OpenSSL and desktop OpenGL development files.
The GL driver needs clip control, SPIR-V specialization, S3TC and RGTC. From the engine directory run

```sh
GALLIUM_DRIVER=llvmpipe bash tests/opengl/run.sh
```

On WSLg with the Mesa D3D12 driver, also try

```sh
GALLIUM_DRIVER=d3d12 bash tests/opengl/run.sh
```

The runner uses GNU coreutils `timeout` to limit the replay process to 120 seconds, with five seconds
for shutdown. Exit 124 indicates a timeout. Other failures also return nonzero.
The test creates a hidden SDL window, which still requires a display.
It does not link the Vulkan loader. Drivers without the compute extension must reject a compute program
before dispatch. Look for the line reporting 96 compute results to confirm that compute actually ran.

## Coverage and limits

- The page test maps synthetic physical pages in a different order and checks cross-page transfers,
  invalid mapping batches, holes and release.
- The replay test checks color and depth targets, individual mip levels and layers, framebuffer copies,
  masked clears, packed vertices, stencil writes, compressed blocks, buffer updates and presentation.
  It compares two full frames and checks interior and exterior pixels. The fragment shader reads a
  location omitted by the vertex shader. The center pixel checks that the shared SPIR-V helper
  supplies the Maxwell default of (0, 0, 0, 1). Adjacent rows on either side of the center
  check that fragment coordinates agree with texture storage when using upper-left clip control.
- The compute test uses three dimensions, driver and compiler constants, a user uniform and a storage
  buffer with guards on both ends.

The replay code expects trusted, in-process command structures and a dedicated GL context. It uses pointers
to runtime objects and does not parse external recordings. It implements a subset of the commands and
rejects unsupported operations. It does not provide guest shader translation, a game memory manager,
complete synchronization, or a usable game backend. The normal engine build never compiles this directory.

### Optional replay paths

Set GL_DIRECT_UBO=1 to bind an aligned guest range directly when it covers the entire
linked uniform block. Smaller or unknown ranges keep the zero-padded copy. The compute
fixture binds the same 16 bytes to an exact block and a larger block with a zero tail.
Nonzero data immediately after the guest range must stay invisible to the shader.

Set GL_TEX_BARRIER=1 to request in-place depth feedback on OpenGL 4.5 or newer, or with
the ARB or NV texture barrier extension. Other contexts take an ordered snapshot. The
depth test checks the selected image during replay and snapshot isolation outside replay.

Run the following on Mesa llvmpipe to exercise both paths and the older context fallback.

```sh
for direct in 0 1; do
    for barrier in 0 1; do
        GL_DIRECT_UBO=$direct GL_TEX_BARRIER=$barrier bash run.sh || exit 1
    done
done
MESA_GL_VERSION_OVERRIDE=4.3 MESA_EXTENSION_OVERRIDE="-GL_ARB_texture_barrier -GL_NV_texture_barrier" \
    GL_DIRECT_UBO=1 GL_TEX_BARRIER=1 bash run.sh
```
