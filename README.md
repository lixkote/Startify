<p align="left"><img src="logonew.png"></p>

Windows 10 style Start menu for Windows 11. Native C++/WinRT and WinUI 3, opens right where the stock menu would.

App list with folders, named tile groups, live tiles, a bunch of tile hover effects and GIF tiles, because why not.

## Install

Grab the installer from [Releases](https://github.com/Lixkote/Startify/releases). Needs Windows 11 x64, nothing else.

## Use

- Right click the menu for settings, they're in Control Panel too
- `Startify.exe --settings` opens settings, `--exit` quits, `--background` starts without showing the menu
- Settings and tiles are in `%USERPROFILE%\Startify`

## Build

Visual Studio 2026 with C++ WinUI app development tools. Open `Startify.sln`, pick Release x64, build. The app lands in `bin\Startify`.

For the installer build the solution first, then compile `Installer\setup.iss` with Inno Setup 6.3+. GitHub Actions does the same on every push.

The old C# version (0.3 and earlier) is in the [old](https://github.com/Lixkote/Startify/tree/old) branch.

The Start button hook uses [MinHook](https://github.com/TsudaKageyu/minhook).
