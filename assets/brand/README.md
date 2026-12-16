# Brand assets

`s-logo.png` is the S logo of Oluwasedago, the developer of this screen. It appears on the start-up page next to "Developed by Oluwasedago".

**Not covered by the MIT licence of this repository.** All rights reserved. The code is yours to reuse under MIT. The logo is not. If you fork this project, replace the logo and the credit line with your own, or remove them:

- swap `assets/brand/s-logo.png` (a transparent PNG; only its shape is used) and run `python tools/brand/make_logo.py`, or
- delete the logo and the credit line in `buildStartup()` in `firmware/app/ui.cpp`.

The firmware draws the logo as an alpha mask in royal blue `#4169E1` (`firmware/app/brand/logo_s.c`, generated).
