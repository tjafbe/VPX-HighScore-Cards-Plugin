# Custom Memory Maps & ROM Aliases

VPX HighScore Cards reads PinMAME NVRAM layouts dynamically from VPX 10.9's bundled `plugins\pinmame\memmaps\` directory.

When a ROM is not yet mapped upstream (for example, Bally 6803 tables or community color/freeplay clone ROMs), you can extend coverage without recompiling the plugin:

1. **ROM Clone Aliases (`rom_aliases.json`):** Map an unindexed clone ROM name to an existing upstream ROM name. Aliases are only used as a fallback when a ROM is not found directly in VPX's `memmaps\index.json`.
2. **Custom Maps (`custom_maps\<rom>.json`):** Drop a `pinball-memory-maps`-compatible JSON file named `<rom>.json` (or containing `_metadata.roms`) into `custom_maps\`. Custom maps support standard encodings (`bcd`, `ch`, `int`), `endian`, `nibble`, `packed`, `scale`, `suffix`, `units`, `mask`, `offsets`, `null: "terminate"`, `default` / `default_value`, and optional map- or field-level `char_map` byte-to-character tables (see `trucksp3.json`).
