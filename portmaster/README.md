# VCMI - Open Heroes 3

VCMI is an open-source engine for Heroes III, offering new and extended possibilities. To use VCMI, you need to own the original data files.

This build supports 64-bit ARM (`aarch64`) devices.

## Installing the port

Extract the downloaded `*-portmaster-aarch64.zip` archive into the ports directory used by your firmware. The main files will have this layout:

```text
ports/
├── VCMI.sh
├── port.json
├── gameinfo.xml
├── README.md
├── cover.png
├── screenshot.jpg
└── vcmi/
    ├── bin/
    ├── config/
    ├── libs/
    ├── Mods/
    ├── default-settings.json
    └── vcmi.md
```

VCMI cannot start without the original Heroes of Might and Magic III data. Before the first launch, use one of the following installation methods.

Always copy the source files into `ports/vcmi`. A successful import removes the selected source from that directory.

### GOG offline installer

Download the complete offline installer from your GOG library. Copy its `.exe` file and every accompanying `.bin` file directly into `ports/vcmi`:

```text
ports/vcmi/
├── setup_heroes_of_might_and_magic_3_*.exe
└── setup_heroes_of_might_and_magic_3_*.bin
```

Do not rename the files. All parts belonging to the installer must be present.

### Original CDs or disc images

Copy the complete contents of the first and second CDs into separate directories:

```text
ports/vcmi/
├── cd1/
│   └── ... complete contents of CD 1 ...
└── cd2/
    └── ... complete contents of CD 2 ...
```

If you have disc images, mount or extract them first. Copy their contents, not the image files themselves.

### Existing Heroes III installation

Copy the complete installed game directory into `ports/vcmi/install`:

```text
ports/vcmi/
└── install/
    ├── Data/
    ├── Maps/
    ├── Mp3/
    └── ... other original game files ...
```

The directory names may differ in letter case depending on the source system. Keep the original structure intact.

## First launch

Start `VCMI - Open Heroes 3` from the Ports menu. The first launch imports the supplied files into `ports/vcmi/data`. Importing can take several minutes.

The imported game data remains in `ports/vcmi/data` and is used by subsequent launches.

If no supported source files are found, the port returns to the system menu. Check the directory names and file placement described above.

## Updating

Extract the newer `*-portmaster-aarch64.zip` archive over the existing port without deleting the current installation. The archive does not contain `data` or `save`, and its bundled mods are merged into the existing `Mods` directory.

- `ports/vcmi/data` contains imported game data and saved games.
- `ports/vcmi/save` contains the VCMI configuration.
- `ports/vcmi/Mods` may also contain additional installed mods.

Do not delete the existing `ports/vcmi` directory before updating. Back up these directories before replacing or removing the port.

## Controls and settings

PortMaster provides the gamepad mapping used to control VCMI. VCMI controller and video settings are stored in `ports/vcmi/save/settings.json`.

## Troubleshooting

Output from the latest launch is written to `ports/vcmi/log.txt`. Include this file when reporting a startup or import problem.

If an import fails after creating `ports/vcmi/data`, remove that incomplete directory before trying again. Do not remove it after a successful import.
