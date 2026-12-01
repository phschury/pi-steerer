# Raspberry Pi website preview

From the `NodeJS` directory, run:

```sh
npm start
```

Open http://127.0.0.1/. The default HTTP port is 80. Set `PORT` to choose a different port. The server runs with Node.js alone. Its page templates and static assets are bundled in `site/`, and its ROI and scan configuration is bundled in `snapshots/`. The Diagnostic Panel is at `/webdiagnostic.html`.

The server listens on all IPv4 interfaces by default (`0.0.0.0`). From another computer, open the Pi's address over HTTP. To bind only to the Pi's loopback interface, run `HOST=127.0.0.1 npm start`.

If port 80 is already in use, Node.js reports the listener's process name and PID when they are visible to the current user. If listener details are unavailable, run `sudo ss -ltnp 'sport = :80'` on the Pi. If it is an existing Node.js instance serving the site, use that instance. To leave the existing listener in place and start a separate instance, run `PORT=8080 npm start` and open port 8080 in your browser. If the Pi denies the bind, the Node.js process needs permission to listen on port 80.

At startup, Node.js serves the Diagnostic Panel with an offline banner while it sends `L` probes to the hardware backend at `127.0.0.1:5001`. The banner clears after the one-byte reply `42`, and the page refreshes once startup DAC calibration reads finish. If a channel does not return a live value, the page uses its archived coefficients where available. GPIO Settings uses the same backend to read and write live pin assignments and verifies writes by reading them back.

Node.js reads ADC calibration and channel mappings from the hardware backend at startup using `DAg` and `DAq`. It reads ADC-use status with `DAr` when serving the Diagnostic Panel. The hardware backend manages the live XML files in `/home/pi/logfiles/`.

## Graphics

The bundled PNGs in `graphics/` reproduce the menu and section labels and the GPIO x/o indicators. They use the bundled FreeSans font, the original GD palette, a one-pixel inset, and the original text baselines. ImageMagick and GD can differ in glyph bounds and antialiasing. To regenerate the PNGs after editing labels in `site/`, run `node build-graphics.mjs` from `NodeJS` with ImageMagick 7 installed. ImageMagick is only used during regeneration.
