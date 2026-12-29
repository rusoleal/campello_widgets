# Agent Instructions

> **Important:** Read `CLAUDE.md` first. It contains the essential project overview, architecture conventions, build instructions, and code style for `campello_widgets`.

`CLAUDE.md` is the primary source of truth for agent context in this repository. It covers:

- Project overview (C++20 Flutter-like UI framework)
- Directory layout (`inc/`, `src/`, `tests/`, `examples/`)
- Build and test commands
- Three-tree architecture (Widget / Element / RenderObject)
- Layout protocol, key subsystems, and code style

Always consult `CLAUDE.md` before making changes to understand conventions, namespace rules (`systems::leal::campello_widgets`), and where to place new files.

## Branches, pull requests and releases

- **Never commit to `main` directly** (a ruleset enforces it: pull request required, `CI result` must pass, no force pushes, no bypass). Work on a branch (`feature/*`, `fix/*`), push it, open a pull request and merge it; version and dependency bumps too.
- **Before a new release, every Campello library must be pinned to its latest release** (`campello_*`, `vector_math`: all of `dependencies/*.cmake` that comes from `github.com/rusoleal`). Compare them, raise the ones that are behind, test, and say so in `CHANGELOG.md`, before the version bump. Raise them in order: if one of them only accepts an older version of another (gltf 0.14.0 needs vector_math below 0.8), it needs its own release first. If one can't be raised, ask the user first and write the reason in the changelog.

  ```bash
  grep -hoE "rusoleal/[a-z_]+" dependencies/*.cmake | sort -u | while read -r r; do echo "$r latest: $(gh release view -R "$r" --json tagName -q .tagName)"; done
  grep -nE "_VERSION [0-9]|GIT_TAG" dependencies/*.cmake
  ```
- **Never publish a release before CI is green.** The release commit reaches `main` through a pull request; once CI on it passes (every job), tag it `vX.Y.Z` and push the tag: `.github/workflows/release.yml` publishes the GitHub Release (title the tag, notes that version's `CHANGELOG.md` section, latest) after checking that the commit is on `main`, its `CI result` check passed and `CMakeLists.txt` has that version. Don't run `gh release create` by hand. Local checks don't replace CI. If CI fails after a tag is public, fix forward with a patch release; never move a tag.
