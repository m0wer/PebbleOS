# PebbleOS custom build

This repository tracks the [official PebbleOS source](https://github.com/coredevices/PebbleOS)
and carries a small patch stack for personal builds. Upstream documentation remains the best
reference for [building](https://pebbleos.readthedocs.io/en/latest/getting_started/index.html)
and [contributing](https://github.com/coredevices/PebbleOS/blob/main/CONTRIBUTING.md).

**[Download the latest firmware release](https://github.com/m0wer/PebbleOS/releases/latest)**

[PebbleApp](https://github.com/m0wer/PebbleApp) is the compatible installer and update client.

## Changes

- Keep sleep across restarts, and count naps of 10 to 59 minutes during Quiet Time or between longer
  sleep periods.
- Record the measured battery current in analytics heartbeats.
- Allow notification dismissal with a double-flick gesture
  ([upstream issue #1595](https://github.com/coredevices/PebbleOS/issues/1595)).
- Add app-data backup support for [PebbleApp](https://github.com/m0wer/PebbleApp).
- Keep the saved data of an app when a write to it was interrupted.

Branches named `publish/*` contain focused changes based directly on the upstream branch.

## Install

Download the PBZ for your exact watch and hardware revision from the
[latest release](https://github.com/m0wer/PebbleOS/releases/latest) or a
[CI prerelease](https://github.com/m0wer/PebbleOS/releases). Use the direct PBZ release or prerelease
assets for installation. GitHub Actions artifact ZIPs also contain debug files and are not recommended
for installation.

- Pebble 2 Duo: `PebbleOS-asterix.pbz`
- Pebble Time 2: `PebbleOS-obelix_dvt.pbz` or `PebbleOS-obelix_pvt.pbz`
- Pebble Round 2: `PebbleOS-getafix_dvt.pbz` or `PebbleOS-getafix_dvt2.pbz`

The app checks the PBZ hardware revision before transferring it, so trying the candidates for your
product is safe. A mismatch reports both revisions, for example
`CORE_OBELIX_DVT != CORE_OBELIX_PVT`: the value on the right is the watch, so use
`PebbleOS-obelix_pvt.pbz`. Revisions are not interchangeable. Release assets are production builds;
`SHA256SUMS` contains their checksums.

Transfer the downloaded `.pbz` file to the phone paired with the watch. In the Pebble app, enable
**Settings > Show debug options**, open the watch in **Devices**, then choose
**Firmware Update Debug > Sideload FW**. See the
[firmware loading guide](docs/pbl/bundle.md) for other
builds and ADB installation.

A normal PBZ update through the app preserves watch settings and data. Factory reset, fast factory
reset, and full-device flashing or erase operations do not.

Update PebbleApp to `1.15.0.4` or newer before installing `v4.48.3-m0wer.1` or newer. Older app
versions discard its battery reports. App data can only be restored for an app that is not installed
and has no saved data on the watch, so restore it before installing the app.

Raw voice recording sessions and the extended sleep diagnostics of earlier builds were removed. Use
the upstream microphone API instead of recording sessions.

## License

PebbleOS remains licensed under [Apache License 2.0](LICENSE), with separately licensed third-party
components. Original patches authored by m0wer are also offered under the [MIT License](LICENSE-MIT)
to the extent that m0wer owns them. The MIT grant does not relicense upstream or third-party code.
