# OptiScaler compatibility layer for Batman: The Enemy Within

[OptiScaler](https://github.com/optiscaler/OptiScaler) swaps the upscaler of a game for another one, such as FSR 4.
That only works in games that already support DLSS, FSR or XeSS, and *Batman: The Enemy Within - The Telltale Series*
supports none of them.

This plugin adds that support. It reads what an upscaler needs from the game's renderer and passes it to OptiScaler
through the DLSS interface. OptiScaler then runs the anti-aliasing and the sharpening, and has the menu.

| Data | Source |
|---|---|
| Color | The image of the game before its own anti-aliasing |
| Depth | The linear depth of the game |
| Motion | The depth prepass of the game, and the camera where no object has motion |
| Jitter | Added by the plugin: a shift of less than one pixel in each frame |

This is a beta. I tested it only on Linux (Proton Experimental) with a Radeon 780M and FSR 4.1.2.
I have not tried Windows, NVIDIA or Intel GPUs, other upscalers, or the Shadows Edition.

| OptiScaler with FSR 4 (full INT8) | Anti-aliasing of the game |
|---|---|
| ![Main menu with the plugin on](docs/images/on.png) | ![Main menu with the plugin off](docs/images/off.png) |

## Install

The game folder is the folder that contains `Batman2.exe`.

1. Download [OptiScaler 0.9.5](https://github.com/optiscaler/OptiScaler/releases/tag/v0.9.5) and extract it to a separate folder.
2. Copy `OptiScaler.dll` from it into the game folder and rename it to `dxgi.dll`. Then add the files for your GPU:

   | GPU | Files for the game folder |
   |---|---|
   | Radeon and other GPUs | `amd_fidelityfx_dx12.dll` and `amd_fidelityfx_upscaler_dx12.dll` from the OptiScaler download |
   | GeForce RTX | [`nvngx_dlss.dll`](https://github.com/NVIDIA/DLSS/blob/main/lib/Windows_x86_64/rel/nvngx_dlss.dll) from NVIDIA, with the "Download raw file" button |
   | Intel Arc | `libxess_dx11.dll` from the OptiScaler download |

3. Extract the ZIP of this plugin into the game folder. Use the `OptiScaler.ini` of this plugin, not the one of OptiScaler.
4. Open `OptiScaler.ini` in a text editor and set the upscaler for your GPU:

   | GPU | Change in `OptiScaler.ini` | Result |
   |---|---|---|
   | Radeon RX 6000 or newer | none | FSR 4 |
   | Integrated Radeon, such as the 780M | `Fsr4ForceEnableInt8=1` | FSR 4, full model |
   | GeForce RTX | `Dx11Upscaler=dlss` | DLSS |
   | Intel Arc | `Dx11Upscaler=xess` | XeSS |
   | Other GPUs | none | FSR 3.1 |

5. Start the game and turn on **Settings > Audio/Display > Graphics > Anti-Aliasing**. The plugin runs in place of it,
   so it does nothing if this setting is off.
6. Press Insert to open the OptiScaler menu and check which upscaler is active. If it shows FSR 2.2, the GPU does not
   support the setting or a file of step 2 is missing.

I tested this only on the 780M. The other rows come from the OptiScaler source and settings.

Proton needs no launch option.

## Keys

| Key | Function |
|---|---|
| F8 | Switch between OptiScaler and the anti-aliasing of the game |
| Insert | OptiScaler menu: upscaler, sharpness |
| F7 | Debug view: motion, then motion source, then off |

## Settings

The comments in `OptiScaler.ini` explain each setting. For everything else, see the documentation of OptiScaler:

- [Wiki](https://github.com/optiscaler/OptiScaler/wiki), with the [known issues](https://github.com/optiscaler/OptiScaler/wiki/Known-Issues)
- [FSR 4: supported GPUs, image quality and Linux](https://github.com/optiscaler/OptiScaler/wiki/FSR4-Compatibility-List)
- [All settings with their defaults](https://github.com/optiscaler/OptiScaler/blob/v0.9.5/OptiScaler.ini), including the DLSS presets and XeSS models

### Ghosting or blurry faces

The Lite model and FSR 3.1 can show ghosting and lose detail, mostly on faces and other parts that the game has no
motion data for. To fix it, close the game and change `OptiScaler.ini`:

- On an integrated Radeon, set `Fsr4ForceEnableInt8=1`. The default there is the smaller Lite model. The full model takes
  about 2 ms more per frame on a 780M.
- On a GeForce RTX or Intel Arc GPU, use DLSS or XeSS as in the install steps.
- On other GPUs, press F8 to go back to the anti-aliasing of the game if the ghosting bothers you.

### Other problems

- If the image is wrong or the game does not start, set `Dx11Upscaler=fsr31`. This runs FSR 3.1 without Direct3D 12.
- If the image is too soft or too sharp, change the sharpness in the OptiScaler menu, or set `Sharpness` under
  `[Sharpness]` from 0.0 to 1.0.

## Problems

Look at `plugins/batman2.log` in the game folder. Add that file to a bug report, with your GPU and your system.
For a log of OptiScaler, add a `[Log]` section with `LogToFile=true` to `OptiScaler.ini`.
Report a problem here first, not to the OptiScaler project.

## Uninstall

Delete these files from the game folder: `dxgi.dll`, `OptiScaler.ini`, `OptiScaler.log`, the files for your GPU from
install step 2, `batman2-optiscaler-README.md`, `batman2-optiscaler-LICENSE.txt`, and the `plugins` folder.

## License

MIT, see [LICENSE](LICENSE). This repository contains only the plugin and its settings.
[OptiScaler](https://github.com/optiscaler/OptiScaler) and [AMD FidelityFX](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) have their own licenses.
This project is not affiliated with Telltale, Warner Bros., DC, AMD, NVIDIA or OptiScaler.

To build it, see [docs/development.md](https://github.com/StefVdHaute/batman-enemy-within-optiscaler/blob/main/docs/development.md).

Written with the help of AI.
