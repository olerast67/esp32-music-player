# Web flasher

`index.html` is the browser flashing page. It uses [ESP Web Tools](https://esphome.github.io/esp-web-tools/) 10.4.0 (loaded from unpkg.com with a pinned version and a subresource integrity hash) and shows one install button per build: Lite (8 MB flash) and Pro (16 MB flash). The page text is in Russian and English.

`manifest-lite.json` and `manifest-pro.json` in this folder are templates with version `0.0.0-dev`. A release replaces them: `tools/release/make_release.py site` copies `index.html`, writes the manifests of the release and puts the merged images (`*-full.bin`, flashed at offset 0) into `firmware/`. The page reads the version from each manifest and hides a button when its image is missing.

## Where the page is published

- On every release, `.github/workflows/release.yml` attaches `esp32-music-player-<version>-web-flasher.zip`, the complete page with images.
- `.github/workflows/pages.yml` deploys the same page to GitHub Pages when the repository variable `PAGES_ENABLED` is `true`. GitHub Pages works for public repositories; a private repository needs a paid plan (Pro, Team or Enterprise), and the site is public even then.

## Testing locally

Web Serial works only on HTTPS pages and on `localhost`:

```bash
python tools/release/make_release.py all --version 0.0.1 --build lite=firmware/build-lite --out dist
cd dist && unzip esp32-music-player-0.0.1-web-flasher.zip && cd esp32-music-player-0.0.1-web-flasher
python -m http.server 8000
```

Then open `http://localhost:8000` in desktop Chrome or Edge.

## Updating ESP Web Tools

Change the version in the `<script>` tag of `index.html` and recompute the hash:

```bash
curl -fsSL https://unpkg.com/esp-web-tools@<version>/dist/web/install-button.js | openssl dgst -sha384 -binary | openssl base64 -A
```
