# lotr360-nx

Work in progress: a native Nintendo Switch port of the Xbox 360 version of *LEGO The Lord of the Rings* (TT Games,
2012). It is built the way our *LEGO Star Wars: The Complete Saga* port is (lswtcs-nx):
- XenonRecomp static recompilation;
- a Switch runtime for the Xbox 360's services;
- OpenGL on Mesa/Nouveau.

**Status (28 November 2026):** in the Ryubing emulator the game boots, loads and draws its first screen (the legal
screen, still cropped). The first console run crashed at start-up (a timer register the Switch does not allow; fix in
progress). Details and every run: `docs/progress-log.md`; plan: `docs/03-plan.md`.

The repository holds no game data. Players will need their own copy of the game:
- Xbox 360, World release, title ID and media ID: see `docs/00-feasibility.md`;
- disc files `default.xex` and `GAME.DAT` to `GAME4.DAT`.

For Claude sessions: start with `CLAUDE.md`.

## Credits and licence

Developed by Gabriel B ([g-brrzzn](https://github.com/g-brrzzn)), on the runtime of the LEGO Star Wars: The Complete Saga
port ([lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx), by Tnes and Gabriel B, continuing KingDariusStim's
[LSWTCS-360-to-Switch-Port](https://github.com/KingDariusStim/LSWTCS-360-to-Switch-Port)). Licence: CC BY-NC-SA 4.0
([`LICENSE`](LICENSE)); the components it is built on and their licences are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

**Disclaimer.** This is a fan project, not affiliated with or endorsed by the LEGO Group, Warner Bros., New Line Cinema,
Middle-earth Enterprises, TT Games, Microsoft or Nintendo. *LEGO The Lord of the Rings* and its content belong to their
owners. The repository contains none of the game's data. Use your own legally obtained copy.

