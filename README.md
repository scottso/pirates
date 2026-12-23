# The `signing` branch

This branch holds one workflow, `.github/workflows/update-branches.yml`, which keeps this fork's branches up to date. The game's source is on the other branches: `main` (the same as [Pannoniae/pirates](https://github.com/Pannoniae/pirates)), `high-res-assets` and `extras`.

**Downloads are not here.** The official releases are on [Pannoniae/pirates64](https://github.com/Pannoniae/pirates64/releases); the signed Mac builds and the extras builds are on [scottso/pirates-releases](https://github.com/scottso/pirates-releases/releases), which also holds the workflows that make them.

Once an hour (GitHub often runs it later) the workflow fast-forwards `main` to upstream, then merges `main` into `high-res-assets` and that into `extras`. It uses no secrets. It stops, and the run is red, in two cases that need a merge by hand (signed) and a push:

- a merge conflict;
- upstream changed a file in `.github/workflows`, which the workflow's token may not push.

```bash
gh workflow run update-branches.yml -R scottso/pirates --ref signing -f dry_run=true     # only logs what it would do
```

This must stay the default branch, because GitHub runs schedules only from there. Do not press "Sync fork" on it: it shares no history with upstream.
