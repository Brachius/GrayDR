# GrayDR EngineLab source copy

This is a separate development copy of the GrayDR/Frostbite source tree. The
stable GrayDR source checkout, portable release, and normal Lich workflow are
outside this directory and must not be modified by EngineLab work.

Current goals:

- Keep the current GrayDR display behavior intact in the isolated copy.
- Provide a reusable session/automation engine behind a clean interface.
- Exercise multiple independent sessions, with six as the current test target
  and room to scale the row-based surface later.
- Build parser behavior from recorded/live DragonRealms output rather than
  copying the entire Lich implementation.
- Keep the engine usable behind GrayDR or another frontend through the
  `RuntimeAdapter` boundary.

The normal isolated GrayDR launch uses the copied connection wizard and
display. The Engine Sessions dock supplies multi-character testing, saved
profiles, automatic authentication, per-row output history, and all-row Lua
start/stop controls. The `--engine-lab` window remains a developer diagnostic
surface for coordinator and recorded/mock socket tests; it is not intended to
replace the GrayDR game frontend.

The current packaged entry point is:

`D:\GrayDR-EngineLab\Launch Engine Lab.cmd`

The copied `.pro.user` files came from the source snapshot, but local build
settings should be generated for this path rather than reusing the stable
checkout's IDE state.
