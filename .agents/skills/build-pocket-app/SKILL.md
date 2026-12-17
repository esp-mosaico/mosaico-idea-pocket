---
name: build-pocket-app
description: Create, modify or review native Mosaico Pocket firmware Apps, including UI, services, reminders and voice actions.
---

# Pocket Apps

Run subcommands via `tools/pocket.py` from the repo root. Read only the relevant sections.

- **Edit** Find the slug in `main/apps/*/*/app.json` or `main/apps/builtin.json`. Preserve ID and slug.
- **Create** Use [`new-app <slug>`](../../../docs/APP_DEVELOPMENT.md). Replace sample logic and tests. Registration is automatic.
- **UI** Choose a [layout](../../../docs/DESIGN_SYSTEM.md). Derive drawing and hit areas from one [control layout](../../../docs/COMPONENTS.md). See [gestures](../../../docs/INTERACTION.md) or [examples](../../../docs/APP_EXAMPLES.md) as needed.
- **[Services](../../../docs/SYSTEM_SERVICES.md)** Consult for storage, alerts, background work or MCP. Never pass workers pointers into the reused foreground arena. Use timestamps to distinguish background updates from refresh on return.

Iterate with `test <slug>` (check for Shell fallback). At review run `design-check <slug>`. Inspect both PNGs and `audit.txt` in `.cache/pocket/screens/<slug>/`. Test gestures and states the screenshots miss.

For shared changes and delivery follow the [checklist](../../../docs/REVIEW_CHECKLIST.md) and [AGENTS.md](../../../AGENTS.md). Use `flash` only on request. It includes `check`.
