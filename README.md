# Pi Steerer

`Server/` contains the Raspberry Pi hardware server. `NodeJS/` contains the web interface and its bundled assets. `logfiles/` contains copies of the hardware configuration XML files.

## Run the web interface on a fresh Raspberry Pi

On Raspberry Pi OS, install Git, Node.js, and npm, then check the Node.js version:

```sh
sudo apt update
sudo apt install git nodejs npm
node --version
```

The app requires **Node.js 18 or newer**. It uses built-in Node.js modules, so you can skip `npm install`. [Raspberry Pi OS package management](https://www.raspberrypi.com/documentation/computers/os.html)

For the first checkout, clone the repository using an SSH key registered with a GitHub account that can access it:

```sh
git clone git@github.com:phschury/pi-steerer.git
cd pi-steerer
```

If you already have a checkout, open its root directory and run `git pull --ff-only`. If the web server is already running, stop it with Ctrl+C and restart it after pulling.

From the repository root, start the web server as your normal user:

```sh
PORT=8080 npm --prefix NodeJS start
```

Open `http://<pi-ip-address>:8080/webdiagnostic.html` from another computer on the same network. To find the Pi’s IP address, run `hostname -I` on the Pi. If you’re using a browser on the Pi itself, open `http://127.0.0.1:8080/webdiagnostic.html`.

Port `8080` lets the web server run without `sudo`. The server runs in the foreground. Press Ctrl+C to stop it.

## Connect the hardware backend

The web interface can start on its own. The Diagnostic Panel shows the hardware as offline until `servSteerer2026` responds on `127.0.0.1:5001`.

On the Pi connected to the hardware, build the backend from the repository root:

```sh
sudo apt install build-essential libcurl4-openssl-dev
make -C Server
```

The backend reads and writes its live XML configuration in `/home/pi/logfiles/`. For a fresh hardware setup, review the repository copies for the target hardware, then seed any missing files:

```sh
sudo mkdir -p /home/pi/logfiles
sudo cp -n logfiles/*.xml /home/pi/logfiles/
```

With the hardware connected and configured, start the backend in a separate terminal from the repository root:

```sh
sudo ./Server/servSteerer2026
```

The backend needs access to `/dev/mem`. The Node.js web server can continue running as your normal user. Once the backend responds, the Diagnostic Panel clears its offline banner and loads live hardware settings.

A `git pull` updates the XML copies in the checkout. To apply a configuration change to live hardware, review the changes and copy the intended XML files into `/home/pi/logfiles/` explicitly.

## Enable Slack startup notifications

The hardware backend sends a Slack direct message when it starts. In your Slack app settings, add the `chat:write` bot scope under **OAuth & Permissions**, then install or reinstall the app in the recipient's workspace. Get the **Bot User OAuth Token** (`xoxb-…`) from that page and copy the recipient's member ID from their Slack profile. [Slack message API documentation](https://docs.slack.dev/reference/methods/chat.postMessage/)

From the repository root, run the following in Bash on the Pi. Paste the token at the hidden prompt and replace `U0123456789` with the recipient's member ID:

```bash
read -r -s -p 'Slack bot token: ' STEERER_SLACK_BOT_TOKEN
printf '\n'
export STEERER_SLACK_BOT_TOKEN
export STEERER_SLACK_USER_ID='U0123456789'

sudo --preserve-env=STEERER_SLACK_BOT_TOKEN,STEERER_SLACK_USER_ID ./Server/servSteerer2026
```

The `--preserve-env` option passes both variables to the hardware backend when it runs under `sudo`. Set them in the shell that launches the backend. The hidden prompt keeps the token out of shell history. Keep the token out of Git.

Check the backend terminal for `Slack startup DM sent` and confirm the message arrived in Slack. If both variables are unset, the backend starts without sending a notification.
