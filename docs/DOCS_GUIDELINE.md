# Documentation Guideline

This guideline governs everything in `docs/` and the top-level `README.md`.

## 1. Core Principle: Docs Describe What Exists

**`docs/` describes only behavior that is implemented, merged, and verified in the current code.**

- Plans, proposals, audits, RFCs, wish lists, and "next steps" do **not** belong in `docs/`.
  - Forward-looking work goes in [`ROADMAP.md`](../ROADMAP.md) (the single planning document).
  - Raw audits and design explorations stay local in `refs/` (gitignored).
- If a feature is removed or changed, the doc that describes it changes **in the same commit**.
- A doc that is wrong is worse than a missing doc. When in doubt, delete the claim.

## 2. Document Set and Ownership

| File | Audience | Describes | Must not contain |
|---|---|---|---|
| `README.md` | Everyone | What Takari is (one paragraph), how to build and run it, links to docs and `ROADMAP.md` | Feature catalogs, roadmap items |
| `docs/USER_GUIDE.md` | End users | Workflows, panels, and shortcuts as they behave today | Internal class names (except where needed to disambiguate), planned features |
| `docs/ARCHITECTURE.md` | Contributors | Layers, targets, module map, data/signal flow, persisted file formats (e.g., `.takari` schema), verified build/runtime gotchas | Bug lists, audit findings, task lists |
| `docs/CONTRIBUTING.md` | Contributors | Environment setup, build/test commands, coding conventions, how to add components and tests | Product direction |
| `docs/DOCS_GUIDELINE.md` | Contributors | This guideline | — |

Adding a new file under `docs/` requires a clear audience that none of the files above already serves. Prefer extending an existing file.

## 3. Writing Rules

1. **English only.** This applies regardless of the language used in conversation.
2. **Present tense, factual.** Write "Enter commits the line and moves to the next one." Never write "will", "planned", "coming soon", "TODO", or "not yet".
3. **No marketing.** Avoid adjectives such as "powerful", "seamless", or "pro-grade". Describe behavior and constraints.
4. **Grounded references.** Every file, class, function, command id, setting, or shortcut you mention must exist at the commit that changes the doc. Use repository-relative paths (`src/ui/app/MainWindowSelection.cpp`).
5. **Shortcuts come from the code.** Shortcut tables must match `src/ui/app/KeymapRegistry.cpp` (and the command dispatcher, once it exists). When a binding changes, the table changes in the same commit. State which keymap profile a table applies to.
6. **Limitations are facts too.** Known limitations of implemented features are allowed, phrased in the present tense: "Waveform extraction is capped at 30 minutes of audio." Bugs that are being worked on belong in issues or the roadmap, not here.
7. **Concise structure.** Use one topic per section, tables for mappings (shortcut → action, field → meaning), and short procedures as numbered steps.
8. **No duplication.** Each fact lives in exactly one doc. Other docs link to it.

## 4. Grounding Stamp

Each doc under `docs/` starts with a line stating the commit it was last verified against:

```markdown
> Verified against `<short-sha>` (YYYY-MM-DD).
```

Update the stamp whenever you re-verify the whole document, not when you edit one line. A stamp older than the last gate closure in `ROADMAP.md` means the doc needs a full verification pass.

## 5. When to Update Docs

| Event | Required doc action |
|---|---|
| A roadmap gate closes | Document what that gate delivered (user-facing behavior in `USER_GUIDE.md`, structure in `ARCHITECTURE.md`). Update stamps. |
| A shortcut, menu item, or default setting changes | Update the affected tables in the same commit. |
| A feature is removed, hidden, or frozen | Remove or adjust its description in the same commit. |
| A build/dependency/toolchain change | Update `CONTRIBUTING.md` and `README.md` in the same commit. |
| A file format changes (`.takari` schema, export targets) | Update the format section in `ARCHITECTURE.md` in the same commit. |

## 6. Review Checklist (Run Before Committing a Doc Change)

- [ ] Every described behavior exists and was observed in code (or a passing test) at this commit.
- [ ] No future tense, no plans, no audit findings.
- [ ] Every referenced path/symbol/command/shortcut exists (search for each one).
- [ ] Shortcut tables match `KeymapRegistry` for the stated profile.
- [ ] No fact is duplicated in another doc.
- [ ] Grounding stamp updated if this was a full verification pass.
- [ ] English only.

## 7. What Is Not Documentation

These must not be committed to `docs/` or the repository root:
- audit reports, bug sweeps, and severity lists (keep them local in `refs/audits/`);
- RFCs and design explorations (keep them local in `refs/`; accepted decisions are summarized in `ROADMAP.md`);
- agent work orders, prompts, and session notes (`.agents/` is local-only).
