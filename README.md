# signing

This branch signs the macOS build. It holds no game source, only:

- `.github/workflows/sign-macos.yml`: the workflow.
- `.github/workflows/extras-macos.yml`, `extras.txt`, `macos/extras/merge.sh`, `macos/extras/notes.sh`: the extras release (see "Extras release").
- `macos/sign/resign.sh`: maintained on this branch (it used to be copied from the `macos-metal` branch of the upstream project, which no longer carries it); it re-signs, notarizes and staples.
- this file.

It is an orphan branch on purpose: the upstream workflows (`macos.yml`, `release.yml`) do not exist on this branch, so as the default branch it
schedules nothing of theirs. They still exist on the fork's other branches (`main` and any pushed tag), so once Actions is enabled, disable them
under Actions (select the workflow, Disable) and do not push upstream tags to the fork: its own `release.yml` would create draft releases there.
Do not use "Sync fork" on this branch: it would merge upstream `main` into it.

## What it does

Players download releases from `Pannoniae/pirates64`, a downloads-only repository (no workflows) whose releases are uploaded by
hand. Its tags look like `1.2.4` (no `v`). Since 2026-12-12 a release can carry the ad hoc signed `Pirates64-macOS-arm64.zip`, which the
`macos` job of `Pannoniae/pirates` `release.yml` builds. This workflow turns that zip into a Developer ID signed, notarized one.

Every 15 minutes the `detect` job (no secrets) lists the newest 10 published pirates64 releases (no drafts, no prereleases) and takes those whose
tag is a plain version (`1.2.4`, digits and dots, no leading `v`) and that have an asset named exactly `Pirates64-macOS-arm64.zip` uploaded within
the last 14 days (older uploads cannot match: upstream's artifacts have expired). It skips a tag whose release on this fork already has
`Pirates64-macOS-arm64-signed.zip` built from the same input (the input's SHA-256 is recorded in that release's notes; a new upload of the
pirates64 zip is signed again), a tag whose sign job for the same input zip failed or was rejected before, and everything while a signing run
waits for approval. For each remaining tag it checks **provenance** before the gated job is ever queued:

1. It downloads the pirates64 asset, computes its SHA-256 and applies the bundle rule of the `sign` job (bundle id; version equals the tag or is
   `0.0.0`). A zip that fails it is never queued.
2. It lists the `release.yml` runs of `Pannoniae/pirates` (push or manual, from that repository) created in the 14 days before the asset's upload time
   (its `updated_at`, so a Mac zip added to a release after it was published still works; newest first, at most 10),
   keeps those whose macOS job concluded `success` (the run itself may have failed on Linux) and whose `macos` artifact has not expired,
   downloads each artifact and hashes the `Pirates64-macOS-arm64.zip` inside it. A tick downloads at most 10 artifacts in all and each run's
   artifact at most once, so a release that matches nothing costs bounded work.
3. Only an exact SHA-256 match proceeds; detect then outputs the tag, the matched run id, that run's `head_sha` and the SHA-256.
   No match: a `::warning::` is logged, that tag is skipped, and older tags are still tried; the run does not fail.

If there is a match, the `sign` job starts and waits for your approval. After you approve it: it downloads the pirates64 asset again and checks
it still has the SHA-256 detect found (so it signs exactly the matched file), checks the bundle (bundle id, signature verifies, version equals the tag
or is `0.0.0`, see below), imports your certificate into a temporary keychain, runs `resign.sh` (sign, notarize, staple), checks the result
(`spctl` says Notarized Developer ID, `stapler validate`, the team id equals the pinned one) and publishes a release on this fork with the
**same tag** as the pirates64 release, titled "Pirates64 <tag> (macOS, Developer ID signed)", target `signing`: `Pirates64-macOS-arm64-signed.zip`
plus `SHA256SUMS.txt`. The notes link the pirates64 release, the matched upstream run and commit, give the input and output SHA-256, the version
note, and say that only signatures changed. Nothing is built here.

Two limits to know. Upstream run artifacts expire after 14 days, so detect has to see a release within about 14 days of the run that built it
(it ticks every 15 minutes). And upstream's manual `release.yml` runs pass `PIRATES_VERSION=main`; CMake reduces that to no digits and falls back
to `0.0.0`, so the bundle of a hand-released zip reads `0.0.0`. The version check accepts the tag or `0.0.0`, and in the
`0.0.0` case the release notes say so. TODO in the workflow: make it strict (version must equal the tag) once upstream passes the version.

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
that is an ad hoc dry run). The new zip's SHA-256 is printed; attach that file to a release (your fork's, or hand it to a maintainer).

Hardened runtime: all the libraries are signed by the same identity, so library validation passes. Tested only ad hoc
(no certificate here): there the libraries have no team id and the app does not start under the hardened runtime unless
signed with `--entitlements` carrying `com.apple.security.cs.disable-library-validation`; with that alone, the headless
intro and ship battle scenes ran as without it. If the Developer ID build fails to load a library the same way, pass such a plist.
Do not add entitlements that the failure does not show. The notarize and staple steps are untested until a certificate exists.

## Extras release

An unofficial macOS build next to each plain signed release: **the exact upstream source commit of the release, plus the fork's pre-merged `extras` branch merged in.** It is for players who want those extras; everyone else uses the plain signed release. The release is titled
"Pirates64 <version> + extras (unofficial: upstream <version> plus features not in upstream)", tagged `<version>-extras` on this fork, and its notes
open with "What this build is": "An **unofficial** macOS build from the <owner> fork, **not an upstream release**: upstream's <version> release (source commit ...)
with these extras merged in", then each extra in plain words, grouped as "Not in upstream" and "Proposed upstream, not merged yet (if upstream merges one, it will be in the official release too)" with the PR links, the branches left out because they are already in upstream, who it is for, that problems with the extras go to this fork's
issues (a problem that also happens on the plain build can go upstream), and how to see what it is: the app reports the same version as the plain
build, the main menu's version line (bottom right) ends in "(<tag>)", e.g. "(1.2.4-extras)" (branch `extras-version-label`), and the `PiratesBuild` key of the app's Info.plist reads
`<tag> (<release commit> + <branch>@<sha>, ...)`:
`defaults read /path/to/Pirates64.app/Contents/Info PiratesBuild`. The release is a normal one but not marked latest (`--latest=false`), so the plain
signed release stays "latest". Assets: `Pirates64-macOS-arm64-extras.zip` and `SHA256SUMS.txt`.

**Detection.** `extras-macos.yml` does not repeat sign-macos.yml's provenance check; it builds on its result. Every 30 minutes its `detect` job takes
the newest release of this fork that sign-macos.yml published (plain version tag, asset `Pirates64-macOS-arm64-signed.zip`, published in the last 14
days) and reads the upstream commit from its notes ("from the commit <url>", written by sign-macos.yml only after it matched the zip to a `release.yml`
run). So the extras build always uses the commit that built the zip upstream released, and exists only after the plain release does. It skips a
version that already has a `<version>-extras*` tag, one whose build or sign job failed or was rejected before (like sign-macos.yml: retry by hand), one
with an open issue "Extras build blocked: <version>", and everything while an extras run waits for approval. Keep the two workflows' secrets and the
keychain steps in step (the extras sign job copies sign-macos.yml's).

**Jobs.** `detect` (no secrets); `build` (macOS runner, read-only token, **no secrets**, because it compiles code from fork branches): merges, builds with
`PIRATES_VERSION=<version>` and `PIRATES_VERSION_LABEL=<tag>` the way upstream's `release.yml` macOS job does (bison, Ninja, Metal toolchain, Wine headers,
`python build.py --mac --app`), adds the `PiratesBuild` key and uploads the unsigned zip; `conflict` (issues: write); `sign` (environment `signing`, so
a second approval per release): replays the merge, signs with the same secrets as sign-macos.yml, notarizes, staples, post-checks, pushes the tag and
publishes. `PiratesBuild` is added before signing: changing Info.plist breaks the bundle's ad hoc signature, and `resign.sh` rejects an input whose
signature does not verify, so the build job seals the bundle again ad hoc (`codesign --force --timestamp=none -s -`, the same call the build's install step
makes for the bundle; the nested libraries keep their signatures) and `resign.sh` then re-signs everything. `resign.sh` is unchanged.

**The `extras` branch and extras.txt.** The extras conflict with each other, so they are pre-merged by hand into one fork branch, `extras`
(upstream `main` plus every extra, conflicts resolved, merges GPG-signed). CI merges only that branch: one `git merge --no-ff` into the release commit.
`extras.txt` says what `extras` contains, as metadata for the notes and the `PiratesBuild` label, not as merge targets: the first line `merge: extras`,
then one `includes: <branch> [#<upstream PR>] <what it is in plain words>` line per extra (text after a ` | ` is a private note, such as why upstream rejected it, and never reaches the notes). For each included branch the build records its commit on the fork
and requires it to be an ancestor of `extras`; if it is not, the build fails with "extras is behind <branch>" (merge the branch into `extras` and push). An included
branch whose upstream PR is merged is listed under "Already in upstream" in the notes (its PR link), one whose commits the release already holds likewise; a
branch without a PR number is never treated as merged upstream. An `internal: <branch> <comment>` line (used for `extras-version-label`, build plumbing and not a feature) is checked like the others and named in the `PiratesBuild` label and the technical details, but left out of the notes' lists of extras. Changing the list does not rebuild anything by itself.

Maintaining `extras`: when upstream moves (a new release commit, or `main` changes), merge upstream `main` into `extras`, resolve, push. When an
extra's branch changes, or a new extra is added, merge that branch into `extras`, resolve, push, and add or keep its `includes:` line in extras.txt on `signing`.
Retire an extra by removing its line once upstream has it (the merge into `extras` stays; it is a no-op then).

**Conflicts.** If merging `extras` into the release commit conflicts, the job fails, nothing is published, and an issue "Extras build blocked: <version>" is
opened (or commented on) **on this fork** naming the tag, the branch and the conflicting files. It means `extras` needs `main` (or that release commit) merged
into it. Fix `extras`, close the issue, start the workflow by hand. The fork needs Issues enabled (forks start with them off). A run where `extras` adds nothing
to the release commit fails with an error and builds nothing.

**Tags.** `<version>-extras`; if it exists (a rebuild, for example after `extras` changed), `-extras.2`, `-extras.3` and so on. `gh workflow run extras-macos.yml --repo <you>/pirates --ref signing -f tag=1.2.4`
forces a build (always a new tag). The merge commit is build-only and not pushed as a branch; only the tag is pushed, and no tag is left behind if the release
cannot be made.

**GPG.** The merge commit that the tag points at is made by CI and is **unsigned** (GitHub shows it as "Unverified"), and the notes and this README say so.
CI cannot sign with the maintainer's key. The alternative, a commit created through the REST git data API with `GITHUB_TOKEN`, is not verified by GitHub
either, as far as GitHub's documentation says: only commits made through the Contents API or GraphQL `createCommitOnBranch` are signed by GitHub, and neither can
make a multi-parent merge; `POST /git/commits` signs only when given a signature. The merges API (`POST /merges`) might give a GitHub-signed merge but needs
a branch on this fork and was not tried. None of this was tested against GitHub. Provenance rests on the merge being reproducible instead: dates, identity and
message are fixed by the plan, and the sign job replays the merge and requires the same commit as the build job, so the tag points at what was built.

**Dry run.** `gh workflow run extras-macos.yml --repo <you>/pirates --ref signing -f dry_run=true -f tag=1.2.4` does everything except the tag push, the release
and the issue: ad hoc identity, no notarization, no environment, no secrets; the zip is the workflow artifact `dry-run-extras-adhoc-signed` for 3 days. If the
fork has no signed release of the version yet, add `-f commit=<upstream commit>`.

Limits: the merge uses the release commit, not `main`; if `extras` was made on a newer `main`, the release commit is older and the merge can still conflict. Pushing the tag may be refused if the push brings
workflow-file changes the fork does not have (`GITHUB_TOKEN` has no `workflows` permission): keep the fork's `main` in step with upstream.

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

5. Turn on GitHub mobile notifications so the approval request reaches you.
6. The `xcode-27` runner label (as in upstream's `release.yml`) must be available to the fork.
7. For the extras release: enable Issues on the fork (conflicts are reported there).

## Dry run

Ad hoc identity, no notarization, no environment, no secrets, no release; the result is a workflow artifact for 3 days.

    gh workflow run sign-macos.yml --repo <you>/pirates --ref signing -f dry_run=true -f release=1.2.4

`release` takes the same provenance check as detection (an explicit run that finds no match fails instead of warning); with `run_id` too, only that
run is tried. With neither input, the newest matching release is used. A dry run with only `run_id=<a release.yml run>` takes that run's `macos`
artifact directly, with no pirates64 release and no provenance check, and skips the version check.

A real run of a specific release (re-signing included): `-f release=1.2.4`. It still needs the approval, and unlike detection it does not skip a
release that is already signed or whose signing failed before. A re-sign replaces the asset and the release notes. It is also the way to sign a
release whose zip is older than 14 days, if you know the run that built it and it is unexpired: add `-f run_id=<that run>`.

## Test mode

A manual end-to-end check, kept permanently. Releases are pirates64 tags, but this runs the real `sign` job (environment approval,
secrets, temporary keychain, team pin, notarization, all post-checks) on an upstream run that is not a release (no provenance check) without publishing a real release.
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
The result is a PRERELEASE on a `signing-test-<run_id>` tag, which detection never takes (its tags are digits and dots only).
Every test-mode piece in the workflow sits between `TEST MODE` and `END TEST MODE` comments.

## Security model

- The upstream artifact is untrusted input. The only things taken from the fork's environment are the secrets, and only
  the `sign` job gets them: it needs the `signing` environment, which only runs from the `signing` branch and only after
  you approve. Nothing runs from a pull request or from upstream code; the checked-out code is this branch.
- The job to approve names the tag and the matched run. Approving means "sign this pirates64 zip, which `release.yml` demonstrably built". The
  provenance check is what makes that true: a zip that someone uploaded to pirates64 by hand and that no `release.yml` run produced (an artifact
  is only created by that workflow's run) never matches, so it is never queued. The match is on the SHA-256 of the exact bytes, and the `sign` job
  re-downloads the asset and re-checks that SHA-256, so a replaced asset between detect and signing is refused. Weakness: whoever can run
  `release.yml` upstream (a maintainer) can still produce a zip that matches; look at the run and commit linked in the job before approving.
- `permissions: {}` at the top; `detect` has `contents: read`, `actions: read`; `sign` has `contents: write` (to
  publish the release); `dry` has `contents: read`.
- Only `run:` steps and the two actions upstream pins (checkout, upload-artifact), at the same commit SHAs; checkout does not
  persist credentials. No `set -x`; the keychain password and the certificate name are masked; the team id is a secret.
- The certificate and API key exist as files only in `$RUNNER_TEMP` (mode 600), the certificate in a temporary keychain
  with a one-hour lock timeout; an `always()` step deletes the keychain and both files and restores the keychain search list.
- The runner is a CI host, not a hardware-isolated machine: anyone who can change this branch can change what the
  approved job runs. Keep the fork's write access to yourself.

## Behaviour to know

- Rejecting an approval request, or a sign job that fails (pre-checks, notarization), stops scheduled detection for that tag and that exact input zip:
  the sign job is named `sign <tag> <input sha256>`, and detect skips a pair whose job failed or was cancelled in the 30 most recent
  completed runs. A new upload of the zip is a new input. Retry by hand with `-f release=<tag>`. (Not verified on GitHub yet: that a rejection
  shows as a failed or cancelled job; if it does not, a rejected tag is requested again on the next tick.)
- GitHub pauses schedules in a repository after 60 days without repository activity. There is no keep-alive here: re-enable
  the workflow (or run it once by hand) when that happens.
- Signing runs are serialised per tag (concurrency group on the sign job), so ticks and manual runs for different tags do not cancel each other;
  detection also skips while a run waits for approval. A manual run with explicit inputs does not skip.
- If a release for the tag already exists on this fork as a draft, publishing fails rather than uploading into it.
- A pirates64 tag whose release on this fork already has `Pirates64-macOS-arm64-signed.zip` from the same input is skipped; if the fork's
  release cannot be read this tick (any API error but "not found"), the tag is skipped for the tick. A manual run re-uploads over an existing
  release (`--clobber`) and rewrites its notes.
