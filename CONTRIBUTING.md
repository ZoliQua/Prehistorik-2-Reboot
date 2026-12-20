# Contributing

Thanks for your interest in Prehistorik 2 Reboot!

- **Never commit game data** (`*.SQZ`, `*.TRK`, executables, extracted graphics or music).
- Keep the original behaviour: a change to game logic should name the routine of the
  DOS executable it follows (`/* original: 1020:xxxx */`). Port-only features are marked `/* port */`
  and should be switchable so the original experience stays available.
- Build both targets before sending a pull request: `make` and `make web`.
- Run the headless level smoke test with a sanitizer build (see the README, *Testing*).
- One topic per pull request, with a short description of what and why.
- By contributing you agree that your contribution is licensed under the MIT License of this project.
