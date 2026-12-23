# Pedalboard build

A personal fork of [Plectrify](https://github.com/60cycle/plectrify) (AGPL-3.0) with:

- a fullscreen mode (button, F11, or all footswitches held on the pi-Stomp) that is remembered;
  `Plectrify.exe --fullscreen` always starts in it
- a pi-Stomp link over the network (UDP: listens on 54344, pedal at 192.168.50.2:9000).
  To change it, put a `pedal.json` in Plectrify's data folder:
  `{ "enabled": true, "port": 54344, "pedalAddress": "192.168.50.2", "pedalPort": 9000 }`
- knobs and sliders that follow a finger for the whole drag
- in Perform, tapping a pedal opens its plugin; the power button is on/off
- no automatic updates
