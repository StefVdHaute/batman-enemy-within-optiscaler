# Development

| Path | Content |
|---|---|
| `src/batman2.c`, `src/*.hlsl` | The game side: finds the passes of the game, adds jitter, collects color, depth and motion |
| `src/shader.c` | Recognises the shaders of the game by their instructions, and adds the motion output to the prepass shaders |
| `src/upscaler.c` | The OptiScaler side: DLSS (NGX) calls, independent of the game |
| `src/plugin.c`, `src/hook.c` | Plugin entry point, import and vtable patches, log |
| `OptiScaler.ini` | Settings for the release |

```sh
nix develop -c ./build.sh
```

Without [Nix](https://nixos.org/download/), put the [MinGW-w64](https://www.mingw-w64.org/) compiler
`x86_64-w64-mingw32-gcc`, `vkd3d-compiler` of [vkd3d](https://gitlab.winehq.org/wine/vkd3d), and `zip` in `PATH`.
The release ZIP goes to `build/`.

## Release

1. Set the new version in `VERSION` and commit it.
2. Push a tag with the same version, such as `v0.1.0`. GitHub Actions then builds the ZIP and publishes the release.
