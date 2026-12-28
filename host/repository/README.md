# Fixture app repository

After `network on` in a GUI test script, the PC build's HTTP client (`src/fakes/fake_http.c`) answers requests from
these files instead of the network, as the app repository's API would:

- `v1/categories.json`, `v1/information.json`: as served by `<server>/v1/categories` and `/v1/information`
- `v1/projects.json`: all projects; `/v1/projects?category=X` and `/v1/projects/<slug>` are derived from it
- `repository/<slug>/`: the files of each project (the `data_path` of `information.json`)

Every project targets all host devices; the binaries are placeholder text files. The projects cover each state
the repository screens show:

| Project | Shows |
|---|---|
| Asteroid field | An update (with `apps on`, version 1.2.0 is installed) |
| Blinky | Installed (with `apps on`, same version) |
| Snake | Not installed; an elf app, so installing it works |
| Flashlight | A script app that needs the MicroPython interpreter; no icon |
| MicroPython | An appfs app: installing it on internal memory fails, the host's AppFS takes no apps |
| Slideshow | `external_only`: needs an SD card |
| Clock widget | A plugin (the plugin view, on targets with launcher plugins) |
