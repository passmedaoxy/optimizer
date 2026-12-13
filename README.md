<h1 align="center">Optimizer</h1>

<p align="center">
  A Windows game booster that tunes your PC while you play, and puts every setting back when you're done.
</p>

<p align="center">
  <a href="https://github.com/passmedaoxy/optimizer/releases/latest/download/optimizer.exe"><b>Download optimizer.exe</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/passmedaoxy/optimizer/releases">All releases</a>
  &nbsp;·&nbsp;
  <a href="https://github.com/passmedaoxy/optimizer-archive">Archive of old builds</a>
</p>

<p align="center">
  <img src="images/overview.png" alt="Optimizer's Overview page while a game runs: a ring showing the game and its FPS, the preset picker, CPU, memory and GPU load, and the tweaks that are on" width="820">
</p>

## My promise

I made Optimizer because I didn't trust the optimizers out there. So here's what you can hold me to:

- **It's free. All of it, forever.** No premium version, no locked tweaks, no "upgrade to unlock". Every setting Windows gives you for free stays free here too.
- **Numbers, not promises.** Optimizer measures your FPS and 1% lows every session, so you can see what it actually does on your PC. If it does nothing for you, it'll show you that too.
- **If a tweak doesn't work, it goes.** When I find a tweak that does nothing, I remove it and say so in the release notes.
- **Everything goes back.** Every change is undone when your game closes, even after a crash. And the code is right here, so you can check every line that does it.
- **Nothing about you leaves your PC unless you click Send.** No ads, no tracking, no bundled extras. The only automatic connections are the update check, the release notes and the news, and Offline mode turns all of them off.

## How it works

Optimizer sits in your tray and waits. When a game you've added starts, it applies the tweaks in your preset. When the game closes, it undoes every one of them and checks that each setting really went back. Your PC is only "optimized" while you're playing.

There are 38 tweaks, and every one explains what it does for performance and what it costs. A few examples:

- **CPU:** the game runs at high priority, cores stay awake, a finer system timer for steadier frame pacing, and background apps moved off the game's cores
- **Memory:** cached memory freed when the game starts, and background apps give up RAM before the game does
- **Network:** the game's packets marked as high priority, TCP tuned for latency, and Wi-Fi background scanning paused
- **GPU:** NVIDIA Low Latency and AMD Anti-Lag, GPU priority, and windowed game optimizations
- **System:** apps you pick get closed (and reopened afterwards), Xbox Game Bar capture and services like Windows Search are paused, and the Ultimate Performance power plan is turned on

<p align="center">
  <img src="images/tweaks.png" alt="The Tweaks page: the In game / Keep on switch, the Recommended preset picked for this PC next to Safe, Balanced, Aggressive and a custom Streaming preset, and the CPU and Memory tweaks with their switches" width="820">
</p>

## Features

- **Presets:** Recommended is picked for your PC from its hardware (cores, RAM, CPU and GPU type, laptop or desktop, and more), and **Why?** lists every choice it made. Or use Safe, Balanced or Aggressive, or make your own. Any game can use its own preset, or force single tweaks on or off.
- **Finds your games:** imports what you have installed on Steam, Epic, GOG, Xbox, Riot, Battle.net, EA, Ubisoft and Rockstar, and can spot new games as you play them.
- **Measures your FPS:** average FPS and 1% lows for every session, with a history and an FPS trend for each game.
- **Find my best preset:** plays your next few sessions of a game on different presets and keeps the one with the best 1% lows.
- **System checks:** flags things that cost FPS all the time, like RAM running below its rated speed (XMP / EXPO off) or download speed left throttled by another tweak tool, with one-click fixes you can undo.
- **Keep on:** 26 settings you can keep on for your whole PC, game or not. **Performance:** a performance power plan, network and USB power saving off, memory compression off, no animations or transparency, fast startup off. **Gaming:** mouse acceleration off, no Sticky Keys pop-up, End task on the taskbar, no surprise restarts after updates, Game Bar capture off, Radeon Anti-Lag on. **Windows clean-up:** telemetry and ads, tips, Copilot, Recall, widgets and Bing in search off. Each one saves what it changed, so turning it off puts your PC back exactly.
- **Help when something goes wrong:** if your PC freezes during or right after a game, Optimizer tells you next time and suggests the Safe preset. Each game also lists the stutter causes no Windows setting can fix, like shader compiling or an uncapped frame rate.
- **Several games at once:** a second game that starts mid-session gets optimized too.
- **Panic button:** <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>R</kbd> reverts everything instantly.
- **Make it yours:** themes, accent colors, fonts and layout options.

<p align="center">
  <img src="images/history.png" alt="The History page: all-time sessions and hours optimized, time per game, and recent sessions with their average FPS and preset" width="820">
</p>

## Safe by design

- **Everything goes back.** Each change is undone when the game closes or you quit, and checked afterwards.
- **Crashes and power cuts are covered.** Before changing a setting, Optimizer saves what it was. If your PC crashes or loses power mid-game, it puts everything back the next time it starts.
- **It never touches your games.** No game files are changed and nothing is injected into a game. Optimizer only changes Windows settings and process priorities.
- **Nothing is sent without you.** It only reads from GitHub by itself: updates, release notes and news. Feedback and crash reports are only sent when you click Send. No tracking, and it never opens a port.
- **Offline mode.** One setting stops every connection. **Strict** also adds a Windows Firewall rule that blocks Optimizer, so Windows itself enforces it.

## Getting started

1. [Download `optimizer.exe`](https://github.com/passmedaoxy/optimizer/releases/latest/download/optimizer.exe) and run it. Windows asks for administrator rights: Optimizer needs them to change system settings.
2. Add your games: **Games → Import games** finds the ones you have installed, or **Add game** for any other.
3. Pick a preset on the Overview page. **Recommended**, the default, is picked for your PC.
4. Play. Optimizer does the rest.

Optimizer updates itself from the About page when a new version is out. Before installing an update, it checks that the download is exactly the file GitHub lists. Your settings live in `%LOCALAPPDATA%\Optimizer`, and the original values it puts back in `%ProgramData%\Optimizer-passmedaoxy`, where only administrators can change them. To remove it completely, type `uninstall` on the Output page: it undoes everything, including the System checks fixes and Keep on settings, and deletes its files.

**Requirements:** Windows 10 or 11, 64-bit. An NVIDIA or AMD graphics card is only needed for the GPU-specific tweaks.

## If Windows or your antivirus blocks it

Optimizer changes system settings, is new and isn't code-signed yet. That's exactly what antivirus programs guess on, so some may flag a new version by mistake. The code is all here, and you can [build it yourself](#build-it-yourself) if you'd rather not trust the download.

First make sure you got it from this repo's [releases](https://github.com/passmedaoxy/optimizer/releases). Then it depends on what you see:

- **"Windows protected your PC":** click **More info**, then **Run anyway**.
- **"Smart App Control blocked an app":** this one only lets signed or well-known apps through, and there's no way to allow a single app. It can only be turned off as a whole, which I wouldn't do just for Optimizer. Signing is on my list.
- **Defender removed it or calls it a virus:** 3.4 is flagged by mistake right now, and I've reported it to Microsoft. If you trust it, you can allow it in **Windows Security → Virus & threat protection → Protection history**. If you'd rather wait, 3.3 is still in [Releases](https://github.com/passmedaoxy/optimizer/releases). Did the update get removed? Your old version may still be next to it as `optimizer.old.exe`: rename that to `optimizer.exe`.
- **Another antivirus flags it:** tell me in the [Discord](https://discord.gg/ryAK6gpr49) or an [issue](https://github.com/passmedaoxy/optimizer/issues), with the name it gives, so I can report it.

## Feedback

Found a bug or have an idea? Use the **Feedback** page in the app, or [open an issue](https://github.com/passmedaoxy/optimizer/issues).

## History

Optimizer started in January 2026 as a little Python script I made for myself, became something my friends used, got rewritten in C++, and turned into the app it is now. The old builds and the full story are in the [archive](https://github.com/passmedaoxy/optimizer-archive).

## Build it yourself

You need Visual Studio 2022 with **Desktop development with C++**. Then double-click `build.cmd`, or run it from any command prompt in the repo folder:

```
build.cmd
```

The exe lands in `x64\Release`. `build.cmd dev` builds the Dev version, with a page of testing tools. A build of your own works the same, except the Feedback page: the address it sends to isn't in the repo, so it says feedback only works in the official build.

**Forking?** Start with [`fork.h`](fork.h): it sets the GitHub repo your builds update from, the name on the exe and the Discord link. Change it first, or your builds will update themselves to the official Optimizer.

## License

Optimizer is free and open source under the [GNU General Public License v3](LICENSE). In plain words:

- **Use it, share it, change it.** For free, for anything, including showing it off in videos.
- **Copies stay open.** If you share a changed version, or build something else from this code, you have to share its full source too, under the same license. A closed-source app, paid or not, can't use this code.
- **No warranty.** It's given as is, like most free software.

Only download Optimizer from this repo's [releases](https://github.com/passmedaoxy/optimizer/releases). A copy from anywhere else may not be the real one.

## Credits

Built with [Dear ImGui](https://github.com/ocornut/imgui) and [nlohmann/json](https://github.com/nlohmann/json). NVIDIA settings go through NVIDIA's [NVAPI](https://github.com/NVIDIA/nvapi), and AMD settings through the Radeon driver itself. Fonts: Sora, Inter, Geist, Manrope, Outfit and JetBrains Mono (SIL Open Font License). Their licenses are in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
