# Engine Lab typed item evidence

Typed item enrichment advances only when a captured fixture proves a field.
Legacy flat inventory/container text remains available unchanged while
`DomainStateProjection` removes display-only context from its item arrays.

## Confirmed fixture behavior

`tests/fixtures/inventory-container.xml` is a sanitized recorded excerpt whose
original acquisition metadata was not retained. It proves these narrow facts:

- the inventory stream includes blank lines, the context line
  `Your worn items are:`, and two indented item lines;
- items listed under that exact context are worn;
- the container update includes `In the pack:` followed by one item; and
- neither excerpt supplies a stable item ID, noun field, numeric quantity,
  stable parent/container ID, or held-state field.

The projection therefore trims item display names, omits blank/context lines,
and sets `worn=true` only for items under the exact captured worn-items header.
It does not infer `held=false`, quantity one, noun text, or parent identity.
Container context is not promoted into an `ItemRecord` and is not converted to
a guessed `parent_observed_id`.

## Compatibility boundary

`dr.inventory()`, `dr.container()`, and legacy JSON fields continue to return
the parser's original line snapshots, including context and spacing. Typed
`dr.state()` and EngineCtl `structured_state` consume the separate normalized
item collection. This preserves old script behavior while allowing typed state
to improve without treating headings as items.

The schema remains version 1 because no field shape changed; a previously
unknown field gained evidence and display-only records were corrected.

## Permanent evidence

`engine-domain-state` proves legacy preservation, typed context removal,
confirmed worn state, unknown held/quantity/identity fields, and equivalent
Lua/JSON projection. `engine-inventory` runs the real recorded parser fixture.

The DevLab manifest now supports zero-based numeric array path segments. Its
three replay modes assert the first typed inventory display name and worn state
plus the first typed container display name, increasing the permanent replay
gate from 81 to 90 assertions.

The complete dedicated gate built all 54 targets with six target workers and
four MinGW jobs, then passed 402 tests across 51 targets. The tooling harness
passed 47 runs/167 assertions, all 18 DevLab replays passed 90 assertions, and
the GUI smoke process was confirmed absent after cleanup.
