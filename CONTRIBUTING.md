# Contributing

Thanks for wanting to help. Bug fixes, new tweaks, better wording: all welcome.

## Getting set up

1. Install Visual Studio 2022 with **Desktop development with C++**.
2. Clone the repo and run `build.cmd` (or `build.cmd dev` for the version with testing tools).
3. Run `x64\Release\optimizer.exe` (or `x64\Dev\optimizer.exe`) as administrator.

[ARCHITECTURE.md](ARCHITECTURE.md) explains how the code fits together and where to add things.

## Before you send a pull request

- **It builds.** Release and Dev, with no new warnings. GitHub checks this on every pull request.
- **Everything goes back.** A new tweak's changes are listed in `tweak_changes`; the framework
  saves each original before anything changes and puts it back when the game closes, or at the next
  start after a crash. Try it: in the Dev build, type `dev fwtest <your tweak>` on the Output page. It
  makes the changes on your PC, puts them back, and says whether everything is exactly as it was.
- **It's honest.** A tweak should do something measurable while a game runs. If it only takes
  effect after a restart, or Windows only reads it at boot, it's not a session tweak (it may fit
  Keep on or System checks instead).
- **Window changes look right.** Check them with the preview (`dev\build_preview.cmd`, then
  `dev\ui_preview.exe --shot out.bmp --page N`), in a light and a dark theme.
- **Open things with `open_as_user`,** never `ShellExecute`: links, files and programs mustn't get Optimizer's administrator rights.
- **No shells.** Use `run_system_tool` for Windows tools and `http_request` for anything online.
  Nothing should start PowerShell or cmd.exe.
- **Keep it small.** One change per pull request is much easier to review.

## Reporting bugs

Open an issue with what happened and what you expected. Include your **dev report**: in
Optimizer, type `dev report` on the Output page and paste what it copies.

## License

Optimizer is GPLv3. By contributing, you agree your changes are released under the same license.
