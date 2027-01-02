# Project Cleaner

Unreal Engine plugin that finds unused assets, shows why, and deletes them safely.

![Project Cleaner: scan, inspect and clean a project](Docs/quickstart.gif)

**Unreal Engine:** 4.27, 5.0 - 5.9  
**Platforms:** Windows, Linux, Mac

## Features

- **Assets**: all unused assets of your project, by folder or as a size map
- **Inspector**: why an asset is used, what uses it and where
- **Issues**: redirectors, external files, corrupted files and empty folders
- **Safe cleanup**: checks everything again before it deletes, and keeps what it is not sure about
- Works with version control, project plugins (Lyra) and World Partition
- Command line, Blueprint and Python support

## Installation

Get it from [Fab](https://www.fab.com/listings/d9892568-d368-4332-bc42-2421d0151949), or:

1. Download the zip for your engine version from [Releases](https://github.com/ashe23/ProjectCleaner/releases)
2. Extract it into the `Plugins` folder of your project
3. Open the project, and click the Project Cleaner button in the toolbar

From source: clone this repository into the `Plugins` folder and build your project. The `main` branch works with every supported engine version.

## Before you clean

> **The plugin deletes files from your project, and it has no undo.**
>
> No tool can know every way a project uses its assets. For example, your code can build an asset path while the game runs, and the plugin can't see that. So an asset in the unused list can still be needed.
>
> - **Have a way back.** Commit everything to version control, or make a full copy of the project folder.
> - **Check the list yourself.** Look through the unused assets, and exclude everything you want to keep.
> - **Test after the cleanup.** Play your main levels and package the project before you commit.

## Links

- [Wiki](https://github.com/ashe23/ProjectCleaner/wiki): how to use every part of the plugin
- [Issues](https://github.com/ashe23/ProjectCleaner/issues): bugs and ideas

## Support

Project Cleaner is free and stays free. If it saved you time, you can [buy me a coffee](https://github.com/sponsors/ashe23) :)

## License

[MIT](LICENSE)
