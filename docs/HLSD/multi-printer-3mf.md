# Multi-printer projects in 3MF

A multi-printer project is a normal OrcaSlicer project 3MF with two additions: the key
`printer_slot` on plates with their own printer, and the file `Metadata/printer_slots.json`.
Sliced files (`.gcode.3mf`) carry the same additions.
The GUI writes them only with the option **Multi-printer projects (experimental)** on.
`printer_slots.json` is written when a plate has its own printer, a printer other than the project
printer is active, or an inactive printer keeps unsaved changes. Otherwise neither addition is
written.

Code: `PartPlate.cpp` (`select_saved_printer_slots`, `printer_slots_to_json`,
`printer_slots_from_json`, `plate_slot_order`, `gcode_plate_slots`, `store_slot_bed`),
`Plater.cpp` (`store_printer_slots`, `restore_printer_slots`, `switch_printer_slot`,
`slot_project_values`, `load_plate_gcode_files`, `plate_printer_colours`,
`render_plate_printer_thumbnail`),
`bbs_3mf.cpp` (`PRINTER_SLOT_ATTR`, `PRINTER_SLOTS_FILE`, `_inactive_printer_filaments`).

## Unchanged parts

- `Metadata/project_settings.config` holds the full configuration that was active when saving
  (printer, process and filaments with unsaved changes), as in OrcaSlicer. If `active_slot` is not
  `-1`, this is a plate printer, not the project printer.
- Other printers are stored by preset name plus their unsaved changes; no presets are embedded
  for them (project-embedded presets are embedded as before).
- Object positions are world coordinates. If a plate has its own printer, plates are laid out in
  one row per printer, in the order of each printer's first plate (`PrinterRowLayout.cpp`);
  otherwise OrcaSlicer's grid is used. The layout itself is not stored.

## `printer_slot` in `Metadata/model_settings.config`

```xml
<plate>
  <metadata key="plater_id" value="2"/>
  <metadata key="plater_name" value=""/>
  <metadata key="locked" value="false"/>
  <metadata key="printer_slot" value="0"/>
  ...
```

0-based index into `slots` of `printer_slots.json`. Plates without the key, or with a value
outside `slots`, use the project printer. The value is read with `atoi`, so a non-numeric value
counts as `0`. Indices are renumbered on every save.

## `Metadata/printer_slots.json`

Example (`active_slot` `-1`: the project printer was active; the slot's `project` is shortened):

```json
{
 "active_slot": -1,
 "project_printer": {
  "changed_filament": "",
  "filament_changes": {},
  "filaments": [
   "Generic PLA @Creality"
  ],
  "print": "0.20mm Standard @Creality Ender3V2",
  "print_changes": {},
  "printer": "Creality Ender-3 V2 0.4 nozzle",
  "printer_changes": {},
  "project": {}
 },
 "slots": [
  {
   "changed_filament": "Generic PLA @System",
   "filament_changes": {},
   "filaments": [
    "Generic PLA @System"
   ],
   "print": "0.20mm Standard @Voron",
   "print_changes": {},
   "printer": "Voron 0.1 0.4 nozzle",
   "printer_changes": {},
   "project": {
    "curr_bed_type": "Textured PEI Plate",
    "filament_colour": "#F2754E",
    "flush_multiplier": "0.3",
    "printable_area": "0x0,120x0,120x120,0x120",
    "printable_height": "120"
   }
  }
 ],
 "version": 1
}
```

| Key | Content |
|---|---|
| `version` | `1`. |
| `active_slot` | Index in `slots` of the printer active when saving. `-1` for the project printer, and for an active printer without a plate (it is then not in `slots`). |
| `project_printer` | Printer entry of the project printer. |
| `slots` | Printers of plates in the order of their first plate, then printers without a plate that keep unsaved changes. Other printers without a plate are dropped. |

A printer entry:

| Key | Content |
|---|---|
| `printer`, `print` | Preset names. |
| `filaments` | Filament preset names, one per filament as of when this printer was last active. |
| `printer_changes`, `print_changes`, `filament_changes` | Unsaved changes to these presets: config key to a string from `ConfigOption::serialize()` (a vector is one string, e.g. `"0.4,0.4"` for floats, `;`-separated for strings, unlike the arrays in `project_settings.config`). `{}` for the active printer. Optional on load. |
| `changed_filament` | Filament preset selected when this printer was last left; `filament_changes` belong to it. Empty for the active printer. |
| `project` | Project values (`PresetBundle::project_config`, e.g. bed type, filament colours, flush volumes, filament maps) as of when this printer was last left, without `wipe_tower_x`, `wipe_tower_y` (plate values), `has_filament_switcher` and `enable_filament_dynamic_map` (device state), plus the printer option `extruder_nozzle_stats`. Saving adds the bed (`printable_area`, `printable_height`, `bed_exclude_area`, `extruder_printable_area`, `extruder_printable_height`): for a printer with plates that is not active, the bed of its plates; for the project printer, while a printer in `slots` is active, the bed of its preset plus `printer_changes`, together with `extruder_clearance_height_to_lid` and `extruder_clearance_height_to_rod` (without the preset, the values read from the file are kept). These values are only used when loading (see Loading); they are not applied when the printer becomes active. Same format as the change objects. `{}` for the active printer, whose values are in `project_settings.config`, and, apart from these values, for a printer added and not left since. Optional on load. It does not keep a printer without a plate in `slots`. |

`printer_changes` never contains `print_host`, `print_host_webui`, `printhost_apikey`,
`printhost_cafile`, `printhost_user`, `printhost_password` or `printhost_port`.

## Saving

- Every 3MF export through `Plater::export_3mf` writes the additions, also sliced files
  (**Export plate sliced file**, **Export all sliced file**). Exceptions, which contain neither:
  files OrcaSlicer creates for a printer (`SaveStrategy::SkipAuxiliary`: G-code upload, config
  upload) and minimal published 3MF. Files sent to a printer are not reopened in OrcaSlicer, so
  they carry no printer slots. Files saved from the command line and calibration files are
  written without these additions. **Send** to a Bambu Lab printer's storage uploads an opened
  sliced file unchanged, with the additions.
- In sliced files each `plate_N.gcode` is sliced with its plate's printer, and
  `Metadata/slice_info.config` describes each plate with the settings it was sliced with:
  `printer_model_id` from the plate's printer preset (from the active printer if that preset is
  missing), and values read from the configuration, such as `nozzle_diameters`, `extruder_type`,
  `nozzle_volume_type`, `timelapse_type`, filament type, colour and ID, and the object names, from
  the plate's slicing. Plates of the active printer use the export configuration.
- Images of a plate whose printer is not active (`plate_N.png`, `plate_no_light_N.png`,
  `top_N.png`, G-code thumbnails) use that printer's `filament_colour` from its `project`, or the
  active printer's colours if it has none. The plate thumbnails in the plate toolbar and the
  plate switcher use the same colours.

## Loading

- The additions are ignored, and all plates use the printer of `project_settings.config`, with
  the option off, for geometry-only imports, without the file, with an empty file or one over
  16 MiB, and with a file that fails any check: not JSON, another `version`, a missing or wrongly
  typed key (missing change objects and `project` count as `{}`), an empty `printer` in `slots`,
  `active_slot` out of range, or a change or `project` value that is not a string or that its
  option cannot read. No case shows a message; a file that fails a check is logged as a warning.
- Unknown JSON keys and unknown config keys are dropped. An enum or bool value that cannot be read
  is replaced (enum by the option's built-in default, bool by `false` unless `enabled` or `on`).
- The active printer's bed comes from `project_settings.config`. Any other printer's bed comes
  from the local printer preset of exactly that name plus its `printer_changes`. Without that
  preset, or without a valid bed from it, the plates keep their printer and `printer_slot`, with
  the bed from its `project` as a placeholder, so the plates keep their saved positions; without
  a valid bed there, with the bed of `project_settings.config`. The printer's own bed replaces it
  once the preset exists and one of its plates is selected. If another printer is active, the
  project printer's bed, printable height and clearance heights (to lid, to rod) come from its
  preset plus `printer_changes`; without the preset, from its `project`, where missing clearance
  heights stay as before opening; without a valid bed there, nothing is restored.
- Plates of a printer whose printer, process or filament preset is missing are not sliced or
  printed. **Print** and print host uploads refuse them, and **Print all** to print hosts skips
  them. Sending over the Bambu Lab network (**Send**, **Send all**, multi-device, **Print all**)
  is not adapted. The names in the slot are kept. After loading, one notification lists these
  printers.
- Objects are not moved.
- As in OrcaSlicer, an object or part filament above the length of `filament_settings_id` in
  `project_settings.config` becomes 1; without that key there is no limit. With the option on,
  objects that `model_settings.config` lists only on plates of printers other than the active
  one use the length of their printer's `filaments` as the limit instead, the longest if there
  are several. Plates with a `printer_slot` outside `slots` count as plates of the project
  printer. An empty `filaments`, and an empty `printer` of the project printer, count as the
  active printer, as such a printer keeps the number of filaments when it becomes active. All
  objects use `project_settings.config` if the file fails a check above, or if
  `project_settings.config` lacks `printable_area` or `printable_height`. Without that bed,
  plates of the active printer, and of printers with neither a printer preset nor a valid
  bed stored in `project`, become plates of the project printer, and the loader cannot tell
  which presets exist.
  Objects of a printer whose printer, process or filament preset is missing keep its limit,
  so the object list can show a filament above the active printer's number of filaments; such
  plates are not sliced.
- When a printer becomes active, its `filaments` set the number of filaments and their presets,
  and its `project` is applied over the current project values; `curr_bed_type` from it also
  becomes the printer's remembered bed type. Only the keys listed for `project` are applied,
  others are dropped, as `project_settings.config` only sets project options. Keys missing from
  `project` keep their current values, so `{}` changes nothing.
- Sliced files (no objects): each plate's G-code is loaded with the configuration of its plate's
  printer. The printers of plates with G-code are selected in turn, the active one first, and
  their plates are loaded while it is selected. If selecting a printer fails, its plates are
  loaded with the printer selected at that time, as in OrcaSlicer. A printer with a missing
  printer, process or filament preset counts as failed.

`project` is optional and does not change `version`: a reader that knows `printer_slots.json`
but not `project` drops it like other unknown keys and loads the rest; saving there writes no
`project`.

Readers without these additions, or with **Multi-printer projects** off, ignore the key and do
not use the file (a reader without them only copies it into its temporary project folder like
other `Metadata/*.json`). All plates get the printer and project values of
`project_settings.config`, and objects can lie outside their plates or on other plates. In sliced
files, plates of other printers then show their G-code on the bed of that printer. Saving there
drops both additions.
