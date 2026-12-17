# geeks4k

geeks4k is a portable-C emulator project for the Amstrad GX4000.

- Keep one deterministic machine behind a small native C interface. Put file IO,
  platform policy, and libretro/libfuturo translation at the edges. Use domain
  names and introduce a boundary when it gives a device, host, or test clear
  ownership.
- Prioritize a qualified libfuturo route from the first usable machine slice.
  Keep libretro as the first owner-play route on RetroArch and ES-DE. Record
  exact artifacts and evidence for each host.
- The owner runs Steam Deck playtests at milestone handoffs and supplies
  feedback. Develop and verify locally with authored homebrew or other
  rights-cleared fixtures. Keep Deck access, commercial cartridge selection,
  and owner playtest results out of implementation acceptance gates. Hand off
  the locally verified artifact with quick test instructions and known limits.
  Verify that the intended recorder produces continuous footage with a
  readable HUD in Gaming Mode before asking the owner to repeat a timed run.
- Prefer a small release-ready vertical slice and early user feedback. Cover
  success, failure and boundary behavior. Use deterministic properties,
  meaningful mutation checks and independent references where they reveal bugs.
  Minimize discoveries into ordinary regression tests.
- Keep dependency trees small and flat. Prefer a few lines of duplicated,
  project-owned code over a new dependency for trivial behavior. Evaluate
  dependencies that replace substantial complex code for maintenance,
  provenance, licensing, portability, and transitive cost.
- Run cheap checks that can catch common setup or consistency failures before
  expensive builds, suites, and host sessions. Measure where time goes before
  adding caches, jobs, or dependencies.
- Give Docker images built for this project a local tag that identifies
  Geeks4K and the build purpose. Record the image digest in replay evidence.
- Keep owner data, firmware, game files and raw playtest logs in `.local/` or
  outside the checkout. Commit only deliberately publishable, rights-cleared
  materials. Read [maintainer workflow](docs/maintainer-workflow.md) before
  committing or packaging. Never include private source locations in public files.
- Maintainers with planning access should read `.planning/bootstrap/START-HERE.md`
  before OpenGSD kickoff and keep `.planning` in its own ignored Git checkout.
  Public contributors and CI can work from the public tree alone.
- Start every new OpenGSD milestone in a fresh context. Save the previous
  handoff, clear context or open a fresh thread in this checkout, and run
  `$gsd-new-milestone`. After initialization, the owner runs
  `$gsd-autonomous` for the active milestone.

Maintainers with private planning access follow the standing milestone workflow
in `.planning/ROLLING-ROADMAP.md` at milestone close and on every
`$gsd-new-milestone` invocation. Read the saved handoff and high-signal
findings, then refresh the immediate, near, mid and long horizons against
the project intent and new evidence. Pick the strongest candidate, fan out
read-only reviews across independent questions, and present one scoped
recommendation to the owner. Reuse prior evidence and revisit claims when
new information could change the decision. Keep this work at milestone
scope so phase planning and execution retain their own decisions. Preserve
the agreed scope and authorization in the active OpenGSD records.
