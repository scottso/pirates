# signing

This branch signs the macOS build and builds the fork's extras release for macOS, Linux and Windows. It holds no game source, only:

- `.github/workflows/sign-macos.yml`: the workflow.
- `.github/workflows/extras-macos.yml` (display name "extras"; the file keeps its name), `extras.txt`, `macos/extras/plan.sh`, `macos/extras/notes.sh`, `macos/extras/player-notes.txt`: the extras release (see "Extras release").
- `macos/sign/dmg.sh`: the published disk image. `make` builds it from `resign.sh`'s zip (`Pirates64.app`, an Applications shortcut, `README.txt` if the input had one, the window layout), signs, notarizes and staples it; `check` verifies and mounts it and checks what players get (only the expected files, the execute permission, `codesign`, and with `--full` also `spctl`, Notarized Developer ID, and `stapler validate` for both the image and the app); `extract` copies the app and readme out; `unpack` does that into a zip, the form `resign.sh` takes.
- `macos/dmg/`: the image's window layout (`background.tiff` and `DS_Store`), made by hand with `make_layout.py` (how is in the script) and committed; the workflows never run that script. The volume must stay named `Pirates64`, or the Finder does not find the background.
- `macos/sign/p64dmg.sh`: our disk image on the pirates64 release: `check` (read only: may it go there?) and `replace` (the upload, below).
- `macos/sign/p64notes.sh`: after the disk image is on the pirates64 release, corrects the Mac line of its notes (below, "The Mac line of the notes").
- `macos/sign/resign.sh`: maintained on this branch (it used to be copied from the `macos-metal` branch of the upstream project, which no longer carries it); it re-signs, notarizes and staples.
- this file.

It is an orphan branch on purpose: the upstream workflows (`macos.yml`, `release.yml`) do not exist on this branch, so as the default branch it
schedules nothing of theirs. They still exist on the fork's other branches (`main` and any pushed tag), so once Actions is enabled, disable them
under Actions (select the workflow, Disable) and do not push upstream tags to the fork: its own `release.yml` would create draft releases there.
Do not use "Sync fork" on this branch: it would merge upstream `main` into it.

## What it does

Players download releases from `Pannoniae/pirates64`, a downloads-only repository (no workflows) whose releases are made by hand. Its tags
look like `1.2.4` (no `v`). **Upstream (`Pannoniae/pirates`) has no tags.** A release is made by dispatching `release.yml` on `main`; a few
minutes later the maintainer hand-uploads that run's Windows `Pirates64.7z` and Linux AppImage to a new pirates64 release (the AppImage under a
different name, but the same bytes). This workflow finds the run by content, makes a Developer ID signed, notarized Mac build of that run's commit
and publishes it in **two places** (since 2026-12-14): attached to the pirates64 release as the disk image `Pirates64-macOS-arm64.dmg` (plus
`Pirates64-macOS-arm64.dmg.sha256`), **in place of upstream's own un-notarized `Pirates64-macOS-arm64.zip`, which is removed** (so players see one Mac download), and as a release of this fork with the same tag (`1.2.4`, made on this branch, title "Pirates64 1.2.4 (macOS,
Developer ID signed)", the same two files byte for byte, notes that link the pirates64 release, the upstream run and its commit, say which input
path was used and give the SHA-256). The image holds `Pirates64.app` (signed, notarized, stapled), an Applications shortcut and `README.txt` (if the input had one), and is itself signed, notarized and stapled. Releases signed before the switch to the disk image (1.3.1) hold our signed `Pirates64-macOS-arm64.zip` (+ `.zip.sha256`) instead; they count as done (below) and ticks leave them alone. **Only releases published at or after `SIGN_SINCE` (2026-12-14T00:00:00Z, an `env` value of the workflow) are handled**; earlier ones (1.2.4 and before) are never touched, by decision: detection does not list them and a manual `-f release=<tag>` for one is refused with a clear message.

Every 15 minutes the `detect` job (no secrets, read-only) looks at the newest 10 published pirates64 releases (no drafts, no prereleases, published
at or after `SIGN_SINCE`, tag is a plain version) and skips a release that is done, one whose sign or build job failed or was rejected before for the
same Windows/Linux assets (the failure memo, below), and everything while another run of this workflow is queued, running or waiting for approval. For the others, **before** the gated job is queued:

1. **Match the upstream run.** Every Windows/Linux asset of the release (`*.7z`, `*.AppImage`; the Mac files are never counted: the memo and the match do not change with them; their SHA-256 is the
   API's asset `digest`) must be byte-identical to a file inside the `windows`/`linux` artifacts of one `release.yml` run of `Pannoniae/pirates`
   (completed, whatever its conclusion: a failed Linux job fails the run while its artifacts and macOS job are fine; event push or workflow_dispatch, head repository upstream), created in the 7 days before the earliest of those uploads, newest
   first, at most 10 runs, at most 8 artifact downloads per tick (the Linux artifact is only fetched when the Windows one matched). Needs at
   least a `.7z`; the assets must have been uploaded within 14 days (artifact retention) for a tick to try. No match: left alone, with a warning.
2. **Pick the Mac input.** If that run's macOS job succeeded and its `macos` artifact is unexpired, the input is **upstream's Mac artifact from
   that run** (a zip or a disk image, whichever upstream's build makes; its bundle id must be `org.pirates64.Pirates64` and its version the tag or `0.0.0`, which for a disk image only the sign job checks). Otherwise (the run's macOS job failed or has no
   unexpired artifact) the input is **built by this workflow**: the `build` job (macOS runner, **no secrets**,
   read-only token; same host tools as upstream's `release.yml` macOS job and `extras-macos.yml`) checks out `Pannoniae/pirates` at the matched
   run's exact `head_sha`, builds it with `python build.py --mac --app` and `-DPIRATES_VERSION=<the pirates64 tag>`, checks the bundle (version equals
   the tag, id, ad hoc signature) and uploads it as a 3-day artifact `mac-built`. A commit that cannot be built or packaged (it predates the Mac
   port, a patch that does not compile) fails the build with a clear error; build and sign jobs are named `build|sign <tag> <key>` (key: the input
   zip's SHA-256, or `@<sha7>` of the commit to build) and a failed one is never retried by a tick (retry by hand with `-f release=<tag>`). The build
   job compiles upstream code unattended (that is why it has no secrets and no write access); the sign job, which has them, only ever receives
   its zip and checks its SHA-256 as `extras-macos.yml` does.
3. **Version.** The bundle must say the pirates64 tag. A dispatch on `main` passes `PIRATES_VERSION=main`, which CMake reduces to `0.0.0` (checked on
   run 49005128867: `CFBundleShortVersionString` `0.0.0`, `CFBundleVersion` the build date, id `org.pirates64.Pirates64`). So when upstream's artifact
   says `0.0.0`, the sign job writes `CFBundleShortVersionString = <tag>` into the `Info.plist` **before anything is signed for real**, re-seals the
   bundle ad hoc (`codesign --force --timestamp=none -s -`, as `extras-macos.yml` does for its `PiratesBuild` key, so `resign.sh` accepts it),
   verifies the re-zipped bundle and logs a warning. If the version already equals the tag (including every self-built input), nothing is changed.
   Any other version fails.

**Done** means: pirates64 has `Pirates64-macOS-arm64.dmg.sha256` and the SHA-256 it records equals the digest of the release's
`Pirates64-macOS-arm64.dmg`, **and** the fork has a release with the same tag whose image agrees with its own `.sha256` and equals pirates64's file;
or the same with our earlier signed `.zip` pair on both sides (a release signed before the switch: done, left alone). The checksum is uploaded last, so an image without it, or one that disagrees with it, is **not done**, and so is a release with only upstream's unsigned zip (it has no checksum). **One
side only** (an interrupted run, or the fork release deleted): a re-run does not sign again, because two signatures of the same app are different
bytes and the two places would stop holding the same file. It downloads our signed file from the side that has it, checks its checksum and the image
as below, and fills in only the missing side (still behind the approval, since it uploads with the token). This needs no upstream artifacts
(they may have expired): the upstream run and commit for the notes are taken from the fork release's earlier notes, or looked up when that is still
possible, and the notes say "not recorded" otherwise. The fork side is judged done from the asset's API digest (no download) when GitHub reports one. A lone checksum asset is repaired.

If there is an input, the `sign` job starts and **waits for your approval (the per-release action: approve it in the `signing` environment, within
14 days of the upstream run, or an upstream artifact is gone; a self-built input lives 3 days)**. Before anything is signed it checks that
`PIRATES64_TOKEN` is set and can write to pirates64 (a clear error otherwise, so no notarization is wasted). It checks the input's SHA-256, the bundle
(and sets the version, step 3), imports your certificate into a temporary keychain, runs `resign.sh` (sign, notarize, staple) and checks the result
(`spctl` says Notarized Developer ID, `stapler validate`, the team id equals the pinned one). Then `macos/sign/dmg.sh make` puts the app in the
disk image and signs, notarizes and staples that too (a second, separate notarization), and `dmg.sh check --full` mounts it and checks it.
**Before signing** (right after the token check) the sign job already checks, read only, that our disk image may go on the release (below), so no notarization is wasted on a release that would refuse it.
The log and the job summary say which input path was used: "upstream's Mac artifact from run <id>" or "built by this workflow from <sha>" (or "copied").

Only then does anything go out, **pirates64 first**, in the step that alone holds the token: it re-checks that the release exists, is published, that its
tag still points at the same commit, and that its Windows/Linux assets (id, update time, digest) are unchanged since detect (so the run match still
holds); then `macos/sign/p64dmg.sh replace`. **What may be replaced:** a `Pirates64-macOS-arm64.dmg` already on the release is replaced only when its SHA-256 equals the input signed here (`source=run`: upstream's unsigned image), or when it is our own earlier one (the checksum asset
records its digest) in a manual `-f release=<tag>` run (a scheduled run that finds it says "already done"); any other file of that name stops the run with a clear message, before signing and again right before the upload.
**In this order, by asset id / name:** our old checksum and image deleted (a re-sign); the image uploaded (retried a few times) and its digest read back; the checksum uploaded **last** (retried) and read back; then the
**Mac zip removed**, only when its SHA-256 equals the input signed here (`source=run`: upstream's unsigned zip) or it is our own earlier signed zip (its `.zip.sha256`, removed with it, records its digest). Any other zip (also upstream's for `source=build` or `copy`,
where there is no hash to compare) is left there with a warning that gives the command to delete it by hand. So upstream's zip stays available until ours is up (an upstream image has the same name as ours, so there is a short gap instead). The fork is replaced the same way (image, checksum, then our old zip pair).
**If the upload is interrupted** the release never reads as done (no checksum, or one that disagrees). If the image did not go up, a manual `-f release=<tag>` run repairs it. If it did but its checksum
failed, it matches nothing we know, so the next run stops and prints the exact `gh release delete-asset` command to run first, then `-f release=<tag>` again. The job fails loudly in both cases, and the failure memo stops
ticks from retrying it: run the manual command. The release's title, tag, draft and latest flags and its other assets are never touched, and its notes only as described next. **Then the fork**
(`GITHUB_TOKEN`, `contents: write`): `gh release create <tag> --target signing --latest` with the same two files (the plain signed release is published as the fork's
Latest; Latest is whichever release, plain or extras, was published last), read back and checked; an existing fork release of that tag has its assets and notes replaced. A **draft** fork release of the tag is an error
(detection refuses it, and the step checks again): nothing is uploaded into a draft.

**The "New since" bullets.** `plan.sh` writes `new.tsv` (one line per upstream PR merged or direct commit since the release; for a PR the title and the first "Player note:" line of its body, read as data only: one line of plain text, at most 300 characters). `notes.sh` picks each bullet's wording in this order: (1) `macos/extras/player-notes.txt` on this branch (`#<PR> <text>`, or `<sha7> <text>` for a direct commit; lines starting with `#` and a non-digit are comments), so any line can be fixed without touching upstream; (2) a line in the PR body starting with `Player note:` (case-insensitive, may be in a list or bold); (3) the raw title, with a `::warning::` naming the PR (or commit) in the run, as a cue to add a line to `player-notes.txt` (and to edit the published notes with `gh release edit --notes-file`). Wording: say what it does for the player, a fix reads as a fix, prefix `macOS: ` or `Linux: ` when only that system is affected, no internal names (libd3d9metal, D3DX, SDL, engine change N). The file is read from this branch's checkout in the publish job, next to `notes.sh`.

**The Mac line of the notes.** Upstream's notes say the Mac app "isn't notarized" and how to open it anyway. Right after the attach step (and also in a manual run that finds our disk image already on pirates64), `macos/sign/p64notes.sh` (same token, never in test or dry-run mode) replaces that one line with
`**Mac:** download \`Pirates64-macOS-arm64.dmg\`. It is signed and notarized, so macOS opens it normally.` It acts only when the release holds our image and checksum and **exactly one** line starts with `**Mac` (any case, so `**macOS`) and says it is not notarized / not signed (isn't, is not, not, un-; `'` or `’`); changelog bullets never match. The line already being right: it says so and does nothing. Zero or several matches, an unreadable or empty body, a body that changed between the read and the write, or a failed write: a `::warning::`, nothing written. Everything else of the body is kept byte for byte (CRLF, trailing newline); only the `body` field is sent (PATCH by release id), and it is read back. Best effort: it never fails the job or stops the fork release.

Two limits to know. Upstream run artifacts expire after 14 days, so approve within that time. And a build of an old commit may simply not compile
on the current runner image: the job fails and the release stays unsigned until someone looks (the failure is the log to read).

## Signing a release locally

`macos/sign/resign.sh` takes the release zip (or a `Pirates64.app`) built by CI or by `build.py --mac --app` in the game repository, re-signs it
with your Developer ID, notarizes it, staples the ticket and writes `Pirates64-macOS-arm64-signed.zip` (the `README.txt` beside the app in the input zip is carried over). The input is
never changed; the work happens in a temporary folder that is removed afterwards. The script is not in the game repository any more: check this
branch out (or copy the script) and run it from here, with the input path pointing at the zip or app you built.

Prerequisites (once):

- Apple Developer Program membership and a "Developer ID Application" certificate with its private key in the login
  keychain (`security find-identity -v -p codesigning`).
- A notarytool keychain profile, preferably with an App Store Connect API key:
  `xcrun notarytool store-credentials <profile> --key <AuthKey.p8> --key-id <id> --issuer <uuid>`. The Apple ID form is
  `xcrun notarytool store-credentials <profile> --apple-id <id> --team-id <team>`: leave `--password` off and notarytool
  prompts for the app-specific password, so the secret stays out of your shell history.
- Without a keychain (CI), pass the API key directly instead of `--notary-profile`:
  `--notary-key <AuthKey.p8> --notary-key-id <id> --notary-issuer <uuid>`. The values are never printed; the script prints
  the notarization submission id and final status.

```bash
macos/sign/resign.sh Pirates64-macOS-arm64.zip \
    --identity "Developer ID Application: Name (TEAMID)" --notary-profile <profile> [--out <dir>]
```

It refuses an input whose bundle id is not `org.pirates64.Pirates64`, whose signature does not verify, that has a Mach-O file other than the executable
and the dylibs directly in `Contents/Frameworks`, or an absolute rpath. It then signs inside out (each library, the executable, the bundle;
`--options runtime --timestamp`, no `--deep`), submits to the notary service and waits (on any failure it prints the notary log), staples, and requires
`spctl -a -vv -t exec` to say `source=Notarized Developer ID`. `--no-notarize` stops after signing (with `--identity -`
that is an ad hoc dry run). The new zip's SHA-256 is printed. Then make the disk image that is published, with the same identity and notary options:

```bash
macos/sign/dmg.sh make Pirates64-macOS-arm64-signed.zip Pirates64-macOS-arm64.dmg \
    --identity "Developer ID Application: Name (TEAMID)" --notary-profile <profile>
macos/sign/dmg.sh check Pirates64-macOS-arm64.dmg --full
```

Hardened runtime: all the libraries are signed by the same identity, so library validation passes. Ad hoc signatures
(`--identity -`) are signed without the hardened runtime: they have no team id, so library validation would reject the
app's own libraries (exit 134 at launch), and ad hoc builds are never notarized. The notarized build is untested until a
certificate exists; if the Developer ID build fails to load a library, pass an `--entitlements` plist carrying
`com.apple.security.cs.disable-library-validation`.
Do not add entitlements that the failure does not show. The notarize and staple steps are untested until a certificate exists.

## Extras release

An unofficial build of the fork's `extras` branch for macOS, Linux (x86-64) and Windows (x64): **upstream `main` plus the fork's extra features**, built exactly as pushed. It is for players who want those extras; everyone else uses the plain release. The release is titled
"Pirates64 <version> + extras (unofficial: upstream plus features not in upstream)", tagged `<version>-extras` on this fork, where `<version>` is the latest release of `Pannoniae/pirates64` (its tag, without a leading `v`). Its notes
open with "What this build is": "An **unofficial** build (macOS build, when only that file is attached) from the <owner> fork, **not an upstream release**: upstream `main` at <commit> (N commits newer than the <version> release) with these extras:", then each extra in plain words, grouped as "Not in upstream" and "Proposed upstream, not merged yet (if upstream merges one, it will be in the official release too)" with the PR links, the extras already in upstream, who it is for (upstream's official release of the version), that problems with the extras go to this fork's
issues (a problem that also happens on the plain build can go upstream), and how to see what it is: the app reports the same version as the plain
build, the main menu's version line (bottom right) ends in "(<tag>)", e.g. "(1.2.4-extras)" (a fork-only commit on `extras`, never proposed upstream), and the `PiratesBuild` key of the app's Info.plist reads
`<tag> (upstream main <base> + extras@<sha> (includes <branch>@<sha>, ...))`:
`defaults read /path/to/Pirates64.app/Contents/Info PiratesBuild`. Assets, a disk image for macOS and `.zip` files for Linux and Windows, each with a `README.txt` that says this is the extras build, what it adds and how to make the High Res Textures row appear (`macos/extras/readme.sh` writes the text; the macOS one is put next to the app before the build's zip is made, the Linux and Windows ones when they are packed): `Pirates64-macOS-arm64-extras.dmg` (`Pirates64.app`, an Applications shortcut and `README.txt`; the required one: `dmg.sh`'s image of `resign.sh`'s zip, app and image both Developer ID signed and notarized; the sign job's post-checks run `dmg.sh check --full` and the team check on the app), then, when their jobs succeeded, `Pirates64-Linux-x86_64-extras.zip` (the AppImage, whose executable permission the zip stores, and `README.txt`) and `Pirates64-Windows-x64-extras.zip` (the build's own package, files at the top level, with `pirates64_readme.txt` extended; the Windows and Linux files are **not code-signed**, Windows SmartScreen may warn), and `SHA256SUMS.txt` (one line a file, `shasum -a 256 -c` reads it). With the extra files the notes add "Which file is for which system" (only the macOS file is signed and notarized) and list only the files that are attached; the notes of a macOS-only release have no "Which file is for which system" section and no per-platform version text.

**Automatic upstream merges.** At the start of every run (schedule and manual) the `update` job, before `detect`, brings the fork up to date through the GitHub API, using the job's `GITHUB_TOKEN` (`contents: write`, this job only; `build` stays read-only and secret-free, `detect` read-only):

1. the fork's `main` is fast-forwarded to upstream's (`POST /repos/<fork>/merge-upstream`, `branch=main`). Fast-forward only: the job first checks with the compare API that the fork's `main` has no commit upstream lacks, and fails with a message if it has; it also fails if the response's `merge_type` is `merge`;
2. if upstream `main` is not in `high-res-assets`, `main` is merged into it ("Merge upstream main into high-res-assets", `POST .../merges`);
3. `high-res-assets` is merged into `extras` ("Merge high-res-assets into extras"; it carries `main` with it), then `main` too if `extras` still lacks it.

`update` outputs the `extras` commit it leaves; `detect` `needs: update` and uses that commit (it reads the ref itself only when the update was skipped), so it builds the post-merge commit and a merge and its build happen in the same run (the sign job still waits for the `signing` approval). Nothing to merge (HTTP 204, or an ahead count of 0) is logged and skipped. **The merges are made by GitHub and are GitHub-signed (web-flow), not by your GPG key**: accepted for these automatic merges (user, 2026-12-14); `extras` therefore gets commits that are not your own signature, and the tag the sign job creates on a web-flow-signed head still shows Verified. Merges you make by hand stay `git merge -S`.

*Conflicts.* HTTP 409, or a message mentioning a conflict, fails the `update` job with an error naming the branches and "merge by hand, signed, and push"; nothing else is attempted, and `detect` and `build` are skipped (the next run tries again). A 403 or "Resource not accessible by integration" is treated as the workflow-file refusal below. Any other API error (for example 422) also fails the job, with the API's message. *Workflow files.* `GITHUB_TOKEN` cannot create commits that change `.github/workflows/*`. If upstream changed a workflow file, the sync or merge is refused; the job recognises a refusal that mentions "workflow" (or a 403) and reports "needs a manual merge" (merge by hand, signed, and push). The API's exact wording for this was not checked against a live refusal, so an unrecognised wording shows as "unexpected API error" with the raw message. *Dry run* (`-f dry_run=true`): `update` writes nothing; it compares with the compare API and logs what it would merge, and the build is of `extras` as it is. *Manual escape hatch:* a manual run with `-f skip_update=true` skips `update` and builds `extras` as it stands (for when the update fails and you want a build anyway); a failed `update` on a scheduled run, or on a manual run without it, blocks `detect`, `build` and `sign`. *Note:* upstream's inherited `macos.yml` (on push to `main`) can stay disabled on the fork (`disabled_manually`) as it is, but this is not required for the sync: pushes made with `GITHUB_TOKEN` never start workflows.

**Schedule.** Hourly, at 23 minutes past every hour (cron `23 * * * *`, UTC; there is no `timezone:` key). Scheduled runs can start a few minutes late, and GitHub delays or drops some. What hourly means: most runs do nothing (the `update` job finds nothing to merge, `detect` finds a tag on the `extras` commit, and the run ends green in about a minute without building). Each new upstream merge that reaches `extras` is built once and can ask for one approval in the `signing` environment, and makes one release (`<version>-extras`, then `.2`, `.3`, ...; each a normal release, and the fork's Latest). An approval you have not answered holds up the later scheduled runs: the run waiting for it keeps the workflow's `tick` concurrency group, one later run waits behind it, and each further hour replaces that waiting one (it shows as a cancelled run with no jobs) until you approve, reject or the approval times out (30 days). A failed `update` (for example a merge conflict) fails every hourly run until you fix it by hand: each is a red run, and GitHub may notify you of each one; it opens no issue and builds nothing. A failed or rejected commit is not rebuilt by ticks, and a manual run (its own concurrency group) is never held up by ticks.

**Maintaining `extras`** (by hand, on your machine, for what the automatic merges do not cover: a conflict, a workflow-file change, a new extra). `extras` is upstream `main` plus every extra's branch. To add or update something:

1. Push the PR branch (it is based on upstream `main`).
2. In `extras`: merge upstream `main` when it moved, and merge the branch, **signed** (`git merge -S`); resolve conflicts there. Push `extras`.
3. On `signing`: add or keep the branch's `includes:` line in `extras.txt`. Retire an extra by removing its line once upstream has it.

At the next run (within the hour, or a manual run) the workflow notices the new `extras` commit and builds it; the sign job then waits for your approval (environment `signing`). A push to `extras` cannot start the workflow itself (GitHub runs a push's workflow files from the pushed commit, and `extras` has none of ours, so this branch's schedule does the looking). Every build is for the **latest upstream release's version**: every build is a normal release, not a pre-release, tagged `<version>-extras`, then `<version>-extras.2`, `.3`, ... and **marked Latest**, so the newest extras build is the fork's Latest release (when the plain signed release of the version is published later, that one becomes Latest instead: Latest is whichever was published last). `extras` must contain the release's source commit; if upstream released since you last merged `main`, the build fails with "extras is older than the release": merge `main`.

**Why build the branch itself.** The pull-request branches are based on upstream `main`, not on a release commit, so "the release plus extras" would silently carry upstream's unreleased commits as well. And building the commit you pushed means the tag points at **a signed commit** (yours, or an update-job merge signed by GitHub; GitHub shows it Verified): the build makes no merge commit, and creating the tag adds no objects to the fork (so no "workflows" permission is needed even though `extras` holds upstream's workflow files).

**What it checks and when it builds.** On each run `detect` (no secrets) reads the latest `Pannoniae/pirates64` release and the commit of the fork's `refs/heads/extras`. A scheduled run builds when: no tag containing `-extras` points at that commit; no build or sign job for that commit failed, was rejected or cancelled before (jobs are named `build|sign <tag> @<sha7>`; push a new commit, or start it by hand to retry); and no other run of this workflow is queued, running or waiting for approval (dry runs do not count; the schedule also has a concurrency group of its own, so at most one tick waits). A manual run always builds (once `update` succeeded, or was skipped with `skip_update`: see below). A tag that points at the commit but has **no release** (a run was cancelled between creating the tag and publishing) is never retried or deleted by a tick: it opens the issue "Extras release incomplete: <tag>" on the fork, and the tick skips that commit; you decide (delete the tag and start a run by hand, or publish the release yourself). Network and API errors fail the run; they are never read as "nothing to do". Keep sign-macos.yml's and this workflow's secrets and keychain steps in step (the sign job copies sign-macos.yml's).

**Jobs.** `update` (merges, above); `detect`; `build` (macOS runner, read-only token, **no secrets**, because it compiles code from fork branches): checks out this branch (scripts, `extras.txt`) and the `extras` commit, runs `macos/extras/plan.sh`, builds with `PIRATES_VERSION=<version>` and `PIRATES_VERSION_LABEL=<tag>` the way upstream's `release.yml` macOS job does (bison, Ninja, Metal toolchain, Wine headers, `python build.py --mac --app`), adds the `PiratesBuild` key and uploads the unsigned zip and the report (artifacts kept 14 days); `sign` (environment `signing`, so an approval per release): checks the zip, signs with the same secrets as sign-macos.yml, notarizes, staples, post-checks, requires that GitHub shows the `extras` commit as **Verified**, creates the tag on it (through the refs API, no force) and publishes the release (`--verify-tag`, `--latest`). If the release cannot be made, the release and the tag are deleted again. `PiratesBuild` is added before signing: changing Info.plist breaks the bundle's ad hoc signature, and `resign.sh` rejects an input whose
signature does not verify, so the build job seals the bundle again ad hoc (`codesign --force --timestamp=none -s -`, the same call the build's install step
makes for the bundle; the nested libraries keep their signatures) and `resign.sh` then re-signs everything. `resign.sh` is unchanged.

*The Linux and Windows builds* (since 2026-12-14) are two more jobs next to `build`, both **optional and independent**: `build-linux` (ubuntu-24.04) takes the steps of upstream's `release.yml` `linux` job (the build image from `linux/docker`, cached until it changes; `port.py prepare`, `enginepatch.py apply`, `gensources.py`, `casefix.py`, `linux/build.sh`, `linux/package/build-appimage.sh`) with `-DPIRATES_VERSION_LABEL=<tag>`, and `build-windows` (windows-2022) runs `python build.py -b` as its `windows` job does, with the environment variable `PIRATES_VERSION_LABEL=<tag>` (read by `tools/modern/stamp_version.ps1`, which puts it into `build_version.h`). Both check out the `extras` commit, have a read-only token, no secrets and no environment; both refuse a program that does not contain the label (an `extras` without the label commit); each makes its `.zip` (above), extracts it again and fails if the `.zip` lacks the program or the readme (Linux: the exact file list and the executable bit; Windows: every file of the build's package; both: the label) and is uploaded as the artifact `extras-linux` / `extras-windows` (14 days). The long steps have their own `timeout-minutes` below the jobs' (a step that times out fails the job; a job-level timeout might count as cancelled, which would stop `sign`). The `High Res Assets` folder of the player's install is linked into the game's folder by the AppImage's `AppRun` (a change on `extras`, branch `extras-linux-src`). `sign` needs all three builds (so the approval is asked once, when everything has finished) but runs whenever the macOS build succeeded (`!cancelled()`, not `always()`): a Linux or Windows job that failed or was skipped leaves its file out of the release, the notes and `SHA256SUMS.txt`, and stays a red job in the run (the release step's summary says which file is missing). An artifact that cannot be downloaded, or whose SHA-256 is not the one its job reported, is left out with a warning, the step summary says which of those it was, and the last step of `sign` (after the release is published, outside the step that can delete it) then fails the job so the run does not stay green. The three build jobs, `sign` and `dry` use `!cancelled() && needs.detect.result == 'success'`, so a manual run with `skip_update` (the `update` job skipped) still builds; none of them runs when `update` or `detect` failed. **"Re-run failed jobs" after a partial release does not add the missing file**: it re-runs `sign`, which stops because the tag exists; build the missing platform again by hand (a new run makes a new `.N` release). A failed macOS build still stops everything, as before. Cost: a run takes as long as the slowest of the three (the Linux image is built from source on a cold cache), and the run is red whenever an optional job failed even though the release went out; a tick does not rebuild such a commit, because the tag exists. Neither job's name matches `build <tag> @<sha7>`, which is what `detect` reads to recognise a failed build of a commit.

**`plan.sh` and extras.txt.** `extras.txt` says what `extras` contains, as metadata for the notes and the `PiratesBuild` label, never as merge targets: `build: extras`, then `includes: <branch> [#<upstream PR>] <what it is in plain words>` lines (`internal: <branch> <comment>` for build plumbing such as `extras-version-label`: checked and named in the label, left out of the notes' lists). Text after a ` | ` (space, bar, space) is a private note and never reaches the notes; a `--` or long dash after the branch (and PR) is dropped. `plan.sh` pins every listed branch to its commit on the fork and requires it to be an ancestor of the built `extras` commit (else it fails: "extras is behind <branch>": merge it and push); computes the upstream base as `git merge-base <extras commit> <upstream main>`; and finds the upstream commit of the version's release (the fork's plain signed release notes, "from the commit <url>", else an upstream tag `v<version>` or `<version>`) to say how many commits newer than the release the base is ("newer than the <version> release" when the release commit is unknown; "upstream's <version> release" when the base is the release commit; a base that does not contain the release commit is an error). A branch is listed under "Already in upstream" only if its commit, or its PR's merge commit, is in the base; a PR merged upstream after that base stays an extra, noted "merged upstream after this base". A branch without a PR number counts as in upstream only when the base holds its commits.

**Dry run.** `gh workflow run extras-macos.yml --repo <you>/pirates --ref signing -f dry_run=true` builds the current `extras` and does everything except the tag, the release and the issue: ad hoc identity, no notarization, no environment, no secrets; the macOS zip (ad hoc signed, with a readme that says so) is the workflow artifact `dry-run-extras-adhoc-signed`, the Linux zip is `extras-linux` and the Windows zip `extras-windows`, for 14 days (the Linux and Windows jobs run in a dry run too). Dry runs use their own concurrency group. `gh workflow run extras-macos.yml --repo <you>/pirates --ref signing` (no dry run) forces a real build of the current commit, with the next tag.

**Upstream's workflows on the fork.** `extras` carries upstream's `.github/workflows/macos.yml` (`on: push: branches: [main]`, and manual) and `release.yml` (`on: push: tags: ['v*']`, and manual). Pushing `extras` triggers neither (branch filter is `main`); the `<version>-extras` tags do not match `v*`, and tags created with `GITHUB_TOKEN` start no workflows anyway. A push to the fork's `main` by hand would run `macos.yml`; keeping them disabled is harmless.

## One-time setup

1. Make `signing` the fork's default branch (schedules run only from the default branch).
2. Settings, Actions: enable Actions for the fork.
3. Settings, Environments: create `signing`. Required reviewers: you. Prevent self-review: off. Deployment branches: selected branches, `signing` only.
4. Add these as secrets of the `signing` environment (not repository secrets), so only an approved job on `signing` sees them:

   | Secret | Value |
   |---|---|
   | `MACOS_CERT_P12_BASE64` | `base64 -i DeveloperID.p12 \| pbcopy` (Developer ID Application certificate and key exported from Keychain Access) |
   | `MACOS_CERT_PASSWORD` | the password you gave the p12 on export |
   | `NOTARY_KEY_P8_BASE64` | `base64 -i AuthKey_XXXX.p8 \| pbcopy` (App Store Connect API key) |
   | `NOTARY_KEY_ID` | the key's id |
   | `NOTARY_ISSUER_ID` | the issuer uuid from the App Store Connect keys page |
   | `APPLE_TEAM_ID` | your 10-character team id; the job fails if the certificate's team differs |

5. Create the token the workflow uses to attach files to the pirates64 release: a **classic** personal access token (not fine-grained) with
   only the `public_repo` scope (pirates64 is public), from an account that can write to `Pannoniae/pirates64`. Store it as an environment secret:

       gh secret set PIRATES64_TOKEN --env signing -R <you>/pirates

   It is referenced only by the sign job's "Check the upload token", "Attach to the pirates64 release" and "Correct the Mac line" steps. If it is missing, expired or has no
   write access, the sign job fails right after approval, before signing and notarization, saying so.
6. Turn on GitHub mobile notifications so the approval request reaches you.
7. The `xcode-27` runner label (as in upstream's `release.yml`) must be available to the fork.
8. For the extras release: enable Issues on the fork (an interrupted publish is reported there), and add your GPG public key to the GitHub account so the merge commits show as Verified.

## Dry run

Ad hoc identity, no notarization, no environment, no secrets, no release; the result is a workflow artifact for 3 days.

    gh workflow run sign-macos.yml --repo <you>/pirates --ref signing -f dry_run=true -f release=<ver>

`release` takes the same run matching as detection (an explicit release that finds no match fails instead of warning); with `run_id` too, only that
run is tried (it must still be a run whose artifacts hold the release's files). A dry run of a self-built input builds it too, then signs ad hoc and makes and checks the (unsigned) disk image. With neither input, the newest matching release is used. A dry run with only `run_id=<a release.yml run>` takes that run's `macos`
artifact directly, with no pirates64 release and no provenance check, and skips the version check.

A real run of a specific release (re-signing included): `-f release=<ver>`; only releases published at or after `SIGN_SINCE` are accepted. It still needs the approval, and unlike detection it does not skip a
release that is already signed or whose signing failed before. A re-sign signs again and replaces our disk image and checksum on both pirates64 and the fork release (and removes our earlier `.zip` and checksum there). With `-f run_id=<run>` only that run is tried; it must still match the release's Windows/Linux assets byte for byte.

## Test mode

A manual end-to-end check, kept permanently. Releases are pirates64 tags, but this runs the real `sign` job (environment approval,
secrets, temporary keychain, team pin, notarization, all post-checks) on an upstream run that is not a release (no provenance check) without touching pirates64 (no token is used).
Run it after:

- renewing the certificate (the current one expires January 2028);
- rotating the .p12 or the notarization key;
- runner image changes;
- upstream changes to `release.yml`.

Steps:

1. Pick a recent upstream `release.yml` run with an unexpired macos artifact. Run artifacts expire after 14 days, so it must be recent.
2. Start it:

       gh workflow run sign-macos.yml --repo scottso/pirates --ref signing -f run_id=<an upstream release.yml run with an unexpired macos artifact> -f test_release=true

3. Approve the run in the `signing` environment.
4. Verify the prerelease `signing-test-<run_id>` (titled "TEST ONLY").
5. Delete it:

       gh release delete signing-test-<run_id> --repo scottso/pirates --cleanup-tag -y

It needs `run_id` and excludes `dry_run` and `release`. Still checked: the run is in Pannoniae/pirates, is `release.yml`, its macOS job succeeded,
the bundle id and the ad hoc signature. Skipped: the pirates64 release, the provenance match and the version check. The input is the run's artifact only.
The result is a PRERELEASE on this fork on a `signing-test-<run_id>` tag, which detection never takes (its tags are digits and dots only).
Every test-mode piece in the workflow sits between `TEST MODE` and `END TEST MODE` comments.

## Security model

- The upstream artifact is untrusted input. The only things taken from the fork's environment are the secrets, and only
  the `sign` job gets them: it needs the `signing` environment, which only runs from the `signing` branch and only after
  you approve. Nothing runs from a pull request or from upstream code; the checked-out code is this branch.
- The job to approve names the tag and the input (`sign <tag> <key>`; the log and summary give the matched run, its commit and whether the input is upstream's artifact or was built here). Approving means "sign the Mac build of the commit that `release.yml` demonstrably built these pirates64 files from". The provenance is the byte match of every Windows/Linux asset of the release with the artifacts of one run (an artifact is only created by that workflow's run), so a release that someone assembled by hand and that no run produced is never queued. The `sign` job re-checks its input's SHA-256, and re-reads the release's Windows/Linux assets just before uploading. Weakness: whoever can run `release.yml` upstream (a maintainer) can produce such a match; look at the run and commit linked in the job before approving. The `build` job runs upstream's code unattended, but with no secrets and a read-only token.
- `permissions: {}` at the top; `detect` has `contents: read`, `actions: read`; `build` has `contents: read`; `sign` has `contents: write` (the fork release and test mode; the pirates64 upload uses `PIRATES64_TOKEN`); `dry` has `contents: read`.
- Only `run:` steps and the two actions upstream pins (checkout, upload-artifact), at the same commit SHAs; checkout does not
  persist credentials. No `set -x`; the keychain password and the certificate name are masked; the team id is a secret.
- The certificate and API key exist as files only in `$RUNNER_TEMP` (mode 600), the certificate in a temporary keychain
  with a one-hour lock timeout; an `always()` step deletes the keychain and both files and restores the keychain search list.
- The runner is a CI host, not a hardware-isolated machine: anyone who can change this branch can change what the
  approved job runs. Keep the fork's write access to yourself.

## Behaviour to know

- Rejecting an approval request, or a sign job that fails (pre-checks, notarization), stops scheduled detection for that tag and that exact input:
  the build and sign jobs are named `build|sign <tag> <key> m:<memo>` (key: the input zip's SHA-256, or `@<sha7>` of the commit to build, or `@copy`; memo: 8 hex of a hash
  of the release's Windows/Linux assets, readable from the release alone). Detect asks for the 50 newest failed, cancelled and timed-out runs directly and skips a tag
  whose memo matches, **before** searching for its upstream run, so a failed release costs no further API calls or downloads. New or replaced Windows/Linux assets are a new memo.
  Retry by hand with `-f release=<tag>`. (Not verified on GitHub yet: that a rejection
  shows as a failed or cancelled job; if it does not, a rejected tag is requested again on the next tick.)
- GitHub pauses schedules in a repository after 60 days without repository activity. There is no keep-alive here: re-enable
  the workflow (or run it once by hand) when that happens.
- Signing runs are serialised per tag (concurrency group on the sign job), so ticks and manual runs for different tags do not cancel each other;
  detection also skips while any other run of this workflow is queued, running or waiting for approval (a dry run counts too, as it cannot be told apart). A manual run with explicit inputs does not skip.
- `PIRATES64_TOKEN` (classic PAT, `public_repo` only) can write to every repository its account can; it is an environment secret, so only a
  sign job approved on the `signing` branch sees it, and only the steps named above reference it (the token check and the attach step). Rotate it if the account's access changes.
- A release that is done (see above) is skipped by ticks; a manual `-f release=<tag>` signs it again and replaces our disk image and checksum in both places.
  If the pirates64 release cannot be read this tick, it is skipped for the tick. A release for which no upstream run matches is left alone with a warning.
- Do not push tags like `1.2.4` to this fork yourself: the fork release is made by the workflow (`--target signing`).
