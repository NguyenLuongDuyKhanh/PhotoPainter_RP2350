## Git Workflow

### Repository context

Inspect `git branch --show-current`, `git remote -v`, and `git status --short` at session start. Do not assume `origin` is a fork or that any specific remote exists.

### Authorization

Creating or amending a local commit requires explicit human approval. Push only on explicit human instruction. Never open, close, or merge a pull request on the human's behalf.

### Branch naming

Use `<type>/<short-description>`:
- `feat/` — new features
- `fix/` — bug fixes
- `refactor/` — code restructuring that preserves behavior
- `docs/` — documentation only
- `chore/` — build, tooling, or maintenance changes

### Commit message format

```
<type>: <short summary (≤50 characters)>

Optional body with relevant facts and verification steps.
```

Types match the branch prefixes above. Do not add AI co-author trailers or generated-by annotations.

### When to commit

Commit only after:
1. The build succeeds with no new warnings.
2. The human has explicitly approved the change.
3. For firmware changes: the human has accepted the behavior change and maintenance responsibility.

Do not commit experiments, failed builds, build warnings, or build directory contents. Check `git status` and `.gitignore` before staging.

### Releases

Publishing a release requires:
1. Updating `firmware.json` with the new version.
2. Committing the version change.
3. The human pushing a matching `vX.Y.Z` tag.
4. Hardware testing of the full OTA flow before the tag is pushed.

The agent may prepare the version commit and describe the required tag command, but must not push the tag or publish the release without explicit human instruction.
