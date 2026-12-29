# app_ham

Portable GSP UI controller for HAM Toolbox. The single scene contains 13 pages:
home, menu, online radio, settings, exam selector, exam quiz, shortwave, CW,
satellite tracking, satellite search, SSTV, FMO monitor, and the shared keyboard.

The component owns UI state, text/color caches, NVS persistence, page transitions
and Canvas callbacks. app_ham.c compiles unchanged on device and in the host
sim_bridge backend. Device services are reached through the internal svc_* shim;
host builds use deterministic simulation state.

app_ham_create() registers Canvas callbacks, creates the 500 ms timer and binds
the GSP event callback. Left/right/up/down flings are animated by stepping page
x/y at 16 ms for 14 steps with cubic ease-in-out. Timer, event and destroy calls
run on the GSP owner thread.

Edit tools/gen_scene.py, then run it to regenerate ui/main.json. Static text is
baked by GSPC. Dynamic Chinese text uses the embedded NotoSansSC-Bold.otf subset
through FreeType; startup calls app_ham_attach_font(). Host scenarios must pass
the same font with sim_bridge run.py --dynamic-font.
