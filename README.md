# Engine999 V4

Engine999 1.5.2 beta · Windows x64 · C++ · DirectX 12 · Qt

[Editor guide](Docs/EditorUserGuide.md) · [Scripting](Docs/ScriptGuide.md) · [Graphics](Docs/GraphicsReference.md) · [Export](Docs/Exporting.md)

This source distribution excludes private project notes, external SDK installations and two character demo projects. Tests requiring those demo assets are omitted from CTest. Discord presence is disabled unless you set E999_DISCORD_CLIENT_ID to your own application ID.

Build configuration is in [CMakePresets.json](CMakePresets.json). Check [CMakeLists.txt](CMakeLists.txt) and [cmake](cmake) for required SDK versions and paths under out/deps. A clean checkout requires additional dependencies.

## Cinema updates

- **1.5.1** · The render queue defaults to 4,096 samples per frame and supports up to 65,536. Use --dlaa for native NVIDIA anti-aliasing on PNG output.

- **1.5.2** · Use --rr for NVIDIA Ray Reconstruction on PNG or linear EXR beauty. Start with --samples 1024. RR and standalone DLAA are mutually exclusive. Compositing passes stay unfiltered.

## License

Engine999 is available under the [MIT License](LICENSE). You can use, modify, and sell copies of the software, including in commercial projects. Keep the copyright and permission notices with all copies or substantial portions of the software.

Third-party code, assets, and SDKs remain subject to their respective licenses.
