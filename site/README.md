# kilobyte-emu.com

The website: plain HTML, CSS and a little JavaScript, with no build step on
the server. Put everything in this folder except `make.py`, `template.html` and
this README in the web server's document root.

- **index.html** is made by `python3 site/make.py` from `template.html` and the
  list of computers in make.py. Change the words in template.html, the
  computers in make.py, then run it again.
- **Downloads** link to `releases/latest/download/<file>` on GitHub, so the
  site doesn't change when a new version comes out. The page asks GitHub's API
  for the version number to show, and picks the visitor's system for the big
  button (Windows, Mac, Linux, Haiku or Android).
- **shots/** are Kilobyte's own screenshots, taken with the desktop app's test
  harness (`KILOBYTE_TEST`, with `KILOBYTE_RAWSHOT=file.bmp` for the bare
  picture) and scaled to each computer's pixel shape.
- **fonts/** are Chakra Petch and IBM Plex Sans (SIL Open Font License, the
  licences beside them), served from the site itself.
