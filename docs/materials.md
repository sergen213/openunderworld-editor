# Materials

The **Materials** panel (Window menu) browses the materials of the uploaded scene: id, vertex / pixel shader status,
blend mode, how many sub-meshes draw with it and how many of those are double-sided. Filter by id or shader hash.

The selected material shows:

- **Textures**: each sampler's texture as an image (the renderer's own upload, both OpenGL and Vulkan), its register,
  source, class and category. Samplers bound to the back / depth buffer copy say so; cube maps and absent textures
  say why there is no image.
- **Registers**: the vertex (c25..) and pixel (c100..) material constants, read only.
- **Vertex / pixel shader**: the D3D9 program's hash and whether it translates to GLSL (`render::sm3::translate`, the
  call the renderers make; failed or absent programs draw with the generic shading). Tabs show the translated GLSL
  and the D3D9 disassembly. **Compile check** compiles the translation for OpenGL 4.5 and Vulkan 1.3 with libshaderc
  and shows the diagnostics.

## Not editable, and why

- Material parameters: the renderers upload each material's registers once per scene from the DRM's material
  records. Changing them would need a per-material override path in both renderers' Original shading; there is none,
  so the panel shows them read only.
- Shader reload: the translated programs come from the game's own bytecode (it does not change), and the engine's
  own GLSL (water, sky, debug views, the sun term) is embedded into the binary at build time (CMake reads the files
  into C++ strings; Vulkan compiles them with glslc). There is no source on disk to reload at run time, so the editor
  has no Reload Shaders command; the compile check covers the translated programs.

## Tests

`tests/editor/materials.json` (`editor_selftest_materials_opengl` / `_vulkan`): the browser's counts, a textured
material's images on both renderers (a renderer swap and back), its translation, disassembly and compile check.
