# Audio panel

Window ▸ Audio (bottom dock). Three tabs.

## Sounds

- **Source**: a loaded unit, `generalbank`, `lara`, or the selected instance's object DRM.
- **Waves**: the DRM's Wave sections (FSB4): sample rate, length, channels, loop points. **Play** decodes the wave and
  plays it on the Sfx bus of the editor's mixer with the panel's volume, semitone shift and loop flag. The world does
  not hear previews and they change no world state.
- **SoundPlex graphs**: for a unit, the graphs its sound emitters start, then the DTP sections that decode to a graph
  naming one of the DRM's Waves or a stream. Each one expands into its node tree (Assignment, ChoiceList, Wave, Stream,
  ...). **Play** runs it through an editor-owned SoundPlayer. References resolve in the source, `generalbank` and `lara`.
- **Stop** ends the preview.

## Emitters

These are the loaded units' sfxmarkers (ambient sound emitters).

- The viewport shows a cross per emitter: cyan, or magenta once overridden.
- Trigger perimeters are drawn as circles: green Enter, red Exit, grey Init.
- The selected emitter also gets its trigger spheres and its attenuation spheres:
  - yellow: full volume inside 158 units;
  - orange: silent beyond the sound's Assignment distance, else 3160.
- **Position** (unit frame) and each trigger's **Radius** are editable when a project is open. They are stored as the
  document's `sfxMarkers` overrides: one undo step per drag, published at once, and the game's sound system re-reads
  the markers.
- **Reset to original** removes the override.
- The sounds themselves (inline SoundPlex graphs) are read-only: the engine has no override path for sound data.
- **Play** previews one of the emitter's sounds. **Focus** moves the camera to the emitter.

## Play log

While the world ticks (Play / Simulate), every sound the game starts is logged with its tick:

- `marker:<unit>:<id>:<sound>`
- `script:` / `slot:` / `anim:` / `voice:<path>` ...
- music variable changes (`music var 0xNN a -> b`)

The log can be filtered and cleared.

## Tests

- `tests/editor/audio.json` (GL and Vulkan): wave and graph preview voices; emitter override, undo / redo and save.
  In Play, Lara placed inside the moved emitter's Enter perimeter logs `marker:l2_cliffhall:3823`.
- gtests: `AudioReal.SfxMarkerOverridesRoundTripAndApply` and `AudioReal.SetSfxMarkerIsUndoablePublishedAndSaved`.
