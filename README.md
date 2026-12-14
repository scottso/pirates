# signing

This branch signs the macOS build. It holds no game source, only:

- `.github/workflows/sign-macos.yml`: the workflow.
- `.github/workflows/extras-macos.yml`, `extras.txt`, `macos/extras/plan.sh`, `macos/extras/notes.sh`: the extras release (see "Extras release").
- `macos/sign/resign.sh`: maintained on this branch (it used to be copied from the `macos-metal` branch of the upstream project, which no longer carries it); it re-signs, notarizes and staples.
- this file.

It is an orphan branch on purpose: the upstream workflows (`macos.yml`, `release.yml`) do not exist on this branch, so as the default branch it
schedules nothing of theirs. They still exist on the fork's other branches (`main` and any pushed tag), so once Actions is enabled, disable them
under Actions (select the workflow, Disable) and do not push upstream tags to the fork: its own `release.yml` would create draft releases there.
Do not use "Sync fork" on this branch: it would merge upstream `main` into it.

## What it does

Players download releases from `Pannoniae/pirates64`, a downloads-only repository (no workflows) whose releases are made by hand. Its tags
look like `1.2.4` (no `v`). Upstream's `release.yml` in `Pannoniae/pirates` runs on a pushed tag `v<version>` (`v1.2.4`) and its `macos` job
builds the ad hoc signed `Pirates64-macOS-arm64.zip`. This workflow turns that into a Developer ID signed, notarized zip and **attaches it to the
pirates64 release itself** (since 2026-12-14; it no longer publishes a plain release on this fork). Only future releases are covered.

Every 15 minutes the `detect` job (no secrets, read-only) looks at the newest 10 published pirates64 releases (no drafts, no prereleases, tag is a
plain version) and skips a release that is already signed, one whose sign job failed or was rejected before for the same input, and everything
while a signing run waits for approval. For the others the input is found like this, **before** the gated job is queued:

- **The usual case: the release has no Mac zip.** Upstream must have the tag `v<version>`; the input is the `macos` artifact of the `release.yml`
  run that tag's push started (`head_branch` is the tag, `head_sha` equals the tag's commit, both in `Pannoniae/pirates`, newest first, at most 10),
  whose macOS job concluded `success` (the run itself may have failed on Linux) and whose artifact has not expired (14 days). So the tag
  and the run are the provenance. A release with no such tag or run is simply left alone (it is logged, not an error).
- **The release carries an unsigned `Pirates64-macOS-arm64.zip`** (uploaded within 14 days): as before, it must be byte-identical (SHA-256) to the zip
  in the `macos` artifact of a `release.yml` run (push or manual, created in the 14 days before the upload; at most 10 artifacts downloaded per tick).
- In both cases the bundle rule applies: one `.app`, bundle id `org.pirates64.Pirates64`, version equals the tag or is `0.0.0`.

**Already signed** means: the release has the asset `Pirates64-macOS-arm64.zip.sha256` (a name nothing upstream produces), and the SHA-256 it
records equals the digest of the release's `Pirates64-macOS-arm64.zip`. Both must agree: a zip replaced afterwards disagrees with the checksum, so it
counts as an unsigned zip again and goes through the byte-identical rule, and a lone checksum (an interrupted upload) is repaired by the next tick.

If there is an input, the `sign` job starts and **waits for your approval (the per-release action: approve it in the `signing` environment, within
14 days of the upstream run or the artifact is gone)**. Before anything is signed it checks that `PIRATES64_TOKEN` is set and can write to pirates64
(it fails with a clear error otherwise, so no notarization is wasted). Then it downloads the input again and checks the SHA-256 detect saw, checks
the bundle, imports your certificate into a temporary keychain, runs `resign.sh` (sign, notarize, staple) and checks the result (`spctl` says
Notarized Developer ID, `stapler validate`, the team id equals the pinned one). Only then does it touch pirates64, in the step that alone holds the
token: it re-checks that the release still exists, is published, and that its tag (in pirates64, and `v<version>` upstream for a run input) still
points at the commits detect saw; it uploads `Pirates64-macOS-arm64.zip.sha256` and then `Pirates64-macOS-arm64.zip` (the signed zip) and reads both back.
If the release already has an unsigned `Pirates64-macOS-arm64.zip` it is replaced (`--clobber`, logged as a notice), but only if it is still the zip
detect hashed (or our own earlier signed zip). The release's title, notes, tag, draft and latest flags and its other assets are never touched.

Two limits to know. Upstream run artifacts expire after 14 days, so approve within that time. And upstream's manual `release.yml` runs pass
`PIRATES_VERSION=main`, which falls back to a bundle version `0.0.0`; the version check accepts the tag or `0.0.0`. TODO in the workflow: make it
strict (version must equal the tag) once upstream passes the version.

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

Hardened runtime: all the libraries are signed by the same identity, so library validation passes. Ad hoc signatures
(`--identity -`) are signed without the hardened runtime: they have no team id, so library validation would reject the
app's own libraries (exit 134 at launch), and ad hoc builds are never notarized. The notarized build is untested until a
certificate exists; if the Developer ID build fails to load a library, pass an `--entitlements` plist carrying
`com.apple.security.cs.disable-library-validation`.
Do not add entitlements that the failure does not show. The notarize and staple steps are untested until a certificate exists.

## Extras release

An unofficial macOS build of the fork's `extras` branch: **upstream `main` plus the fork's extra features**, built exactly as pushed. It is for players who want those extras; everyone else uses the plain release. The release is titled
"Pirates64 <version> + extras (unofficial: upstream plus features not in upstream)", tagged `<version>-extras` on this fork, where `<version>` is the latest release of `Pannoniae/pirates64` (its tag, without a leading `v`). Its notes
open with "What this build is": "An **unofficial** macOS build from the <owner> fork, **not an upstream release**: upstream `main` at <commit> (N commits newer than the <version> release) with these extras:", then each extra in plain words, grouped as "Not in upstream" and "Proposed upstream, not merged yet (if upstream merges one, it will be in the official release too)" with the PR links, the extras already in upstream, who it is for (upstream's official release of the version), that problems with the extras go to this fork's
issues (a problem that also happens on the plain build can go upstream), and how to see what it is: the app reports the same version as the plain
build, the main menu's version line (bottom right) ends in "(<tag>)", e.g. "(1.2.4-extras)" (branch `extras-version-label`), and the `PiratesBuild` key of the app's Info.plist reads
`<tag> (upstream main <base> + extras@<sha> (includes <branch>@<sha>, ...))`:
`defaults read /path/to/Pirates64.app/Contents/Info PiratesBuild`. Assets: `Pirates64-macOS-arm64-extras.zip` and `SHA256SUMS.txt`.

**Maintaining `extras`** (by hand, on your machine; CI merges nothing). `extras` is upstream `main` plus every extra's branch. To add or update something:

1. Push the PR branch (it is based on upstream `main`).
2. In `extras`: merge upstream `main` when it moved, and merge the branch, **signed** (`git merge -S`); resolve conflicts there. Push `extras`.
3. On `signing`: add or keep the branch's `includes:` line in `extras.txt`. Retire an extra by removing its line once upstream has it.

Within about 30 minutes of the push the workflow notices the new `extras` commit and builds it; the sign job then waits for your approval (environment `signing`). A push to `extras` cannot start the workflow itself (GitHub runs a push's workflow files from the pushed commit, and `extras` has none of ours, so this branch's schedule does the looking). Every build is for the **latest upstream release's version**: the first build of a version is a normal release (`<version>-extras`, not marked latest, so the plain release stays "latest"); every later build is a **pre-release** (`<version>-extras.2`, `.3`, ...). So a push gives a pre-release, and the first build after upstream publishes a new release is a normal one. `extras` must contain the release's source commit; if upstream released since you last merged `main`, the build fails with "extras is older than the release": merge `main`.

**Why build the branch itself.** The pull-request branches are based on upstream `main`, not on a release commit, so "the release plus extras" would silently carry upstream's unreleased commits as well. And building the commit you pushed means the tag points at **your own GPG-signed commit** (GitHub shows it Verified): CI makes no merge commit, and creating the tag adds no objects to the fork (so no "workflows" permission is needed even though `extras` holds upstream's workflow files).

**What it checks and when it builds.** Every 30 minutes `detect` (no secrets) reads the latest `Pannoniae/pirates64` release and the commit of the fork's `refs/heads/extras`. A tick builds when: no tag containing `-extras` points at that commit; no build or sign job for that commit failed, was rejected or cancelled before (jobs are named `build|sign <tag> @<sha7>`; push a new commit, or start it by hand to retry); and no other run of this workflow is queued, running or waiting for approval (dry runs do not count; the schedule also has a concurrency group of its own, so at most one tick waits). A manual run always builds. A tag that points at the commit but has **no release** (a run was cancelled between creating the tag and publishing) is never retried or deleted by a tick: it opens the issue "Extras release incomplete: <tag>" on the fork, and the tick skips that commit; you decide (delete the tag and start a run by hand, or publish the release yourself). Network and API errors fail the run; they are never read as "nothing to do". Keep sign-macos.yml's and this workflow's secrets and keychain steps in step (the sign job copies sign-macos.yml's).

**Jobs.** `detect`; `build` (macOS runner, read-only token, **no secrets**, because it compiles code from fork branches): checks out this branch (scripts, `extras.txt`) and the `extras` commit, runs `macos/extras/plan.sh`, builds with `PIRATES_VERSION=<version>` and `PIRATES_VERSION_LABEL=<tag>` the way upstream's `release.yml` macOS job does (bison, Ninja, Metal toolchain, Wine headers, `python build.py --mac --app`), adds the `PiratesBuild` key and uploads the unsigned zip and the report (artifacts kept 14 days); `sign` (environment `signing`, so an approval per release): checks the zip, signs with the same secrets as sign-macos.yml, notarizes, staples, post-checks, requires that GitHub shows the `extras` commit as **Verified**, creates the tag on it (through the refs API, no force) and publishes the release (`--verify-tag`, `--latest=false`, plus `--prerelease` for `.N`). If the release cannot be made, the release and the tag are deleted again. `PiratesBuild` is added before signing: changing Info.plist breaks the bundle's ad hoc signature, and `resign.sh` rejects an input whose
signature does not verify, so the build job seals the bundle again ad hoc (`codesign --force --timestamp=none -s -`, the same call the build's install step
makes for the bundle; the nested libraries keep their signatures) and `resign.sh` then re-signs everything. `resign.sh` is unchanged.

**`plan.sh` and extras.txt.** `extras.txt` says what `extras` contains, as metadata for the notes and the `PiratesBuild` label, never as merge targets: `build: extras`, then `includes: <branch> [#<upstream PR>] <what it is in plain words>` lines (`internal: <branch> <comment>` for build plumbing such as `extras-version-label`: checked and named in the label, left out of the notes' lists). Text after a ` | ` (space, bar, space) is a private note and never reaches the notes; a `--` or long dash after the branch (and PR) is dropped. `plan.sh` pins every listed branch to its commit on the fork and requires it to be an ancestor of the built `extras` commit (else it fails: "extras is behind <branch>": merge it and push); computes the upstream base as `git merge-base <extras commit> <upstream main>`; and finds the upstream commit of the version's release (the fork's plain signed release notes, "from the commit <url>", else an upstream tag `v<version>` or `<version>`) to say how many commits newer than the release the base is ("newer than the <version> release" when the release commit is unknown; "upstream's <version> release" when the base is the release commit; a base that does not contain the release commit is an error). A branch is listed under "Already in upstream" only if its commit, or its PR's merge commit, is in the base; a PR merged upstream after that base stays an extra, noted "merged upstream after this base". A branch without a PR number counts as in upstream only when the base holds its commits.

**Dry run.** `gh workflow run extras-macos.yml --repo <you>/pirates --ref signing -f dry_run=true` builds the current `extras` and does everything except the tag, the release and the issue: ad hoc identity, no notarization, no environment, no secrets; the zip is the workflow artifact `dry-run-extras-adhoc-signed` for 14 days. Dry runs use their own concurrency group. `gh workflow run extras-macos.yml --repo <you>/pirates --ref signing` (no dry run) forces a real build of the current commit, with the next tag.

**Upstream's workflows on the fork.** `extras` carries upstream's `.github/workflows/macos.yml` (`on: push: branches: [main]`, and manual) and `release.yml` (`on: push: tags: ['v*']`, and manual). Pushing `extras` triggers neither (branch filter is `main`); the `<version>-extras` tags do not match `v*`, and tags created with `GITHUB_TOKEN` start no workflows anyway. Pushing the fork's `main` would run `macos.yml`; keep them disabled as above.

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

   It is referenced only by the sign job's "Check the upload token" and "Attach to the pirates64 release" steps. If it is missing, expired or has no
   write access, the sign job fails right after approval, before signing and notarization, saying so.
6. Turn on GitHub mobile notifications so the approval request reaches you.
7. The `xcode-27` runner label (as in upstream's `release.yml`) must be available to the fork.
8. For the extras release: enable Issues on the fork (an interrupted publish is reported there), and add your GPG public key to the GitHub account so the merge commits show as Verified.

## Dry run

Ad hoc identity, no notarization, no environment, no secrets, no release; the result is a workflow artifact for 3 days.

    gh workflow run sign-macos.yml --repo <you>/pirates --ref signing -f dry_run=true -f release=1.2.4

`release` takes the same provenance check as detection (an explicit run that finds no match fails instead of warning); with `run_id` too, only that
run is tried. With neither input, the newest matching release is used. A dry run with only `run_id=<a release.yml run>` takes that run's `macos`
artifact directly, with no pirates64 release and no provenance check, and skips the version check.

A real run of a specific release (re-signing included): `-f release=1.2.4`. It still needs the approval, and unlike detection it does not skip a
release that is already signed or whose signing failed before. A re-sign replaces our signed zip and checksum on the pirates64 release. With `-f run_id=<run>` only that run is tried; it must still be the run of the
release's tag `v<release>` (or, for an unsigned zip on the release, a run that built exactly that zip) and its artifact unexpired.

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
- The job to approve names the tag and the matched run. Approving means "sign this pirates64 zip, which `release.yml` demonstrably built". The
  provenance check is what makes that true: a zip that someone uploaded to pirates64 by hand and that no `release.yml` run produced (an artifact
  is only created by that workflow's run) never matches, so it is never queued. The match is on the SHA-256 of the exact bytes, and the `sign` job
  re-downloads the asset and re-checks that SHA-256, so a replaced asset between detect and signing is refused. Weakness: whoever can run
  `release.yml` upstream (a maintainer) can still produce a zip that matches; look at the run and commit linked in the job before approving.
- `permissions: {}` at the top; `detect` has `contents: read`, `actions: read`; `sign` has `contents: write` (only test mode uses it, for the prerelease on this fork); `dry` has `contents: read`.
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
- `PIRATES64_TOKEN` (classic PAT, `public_repo` only) can write to every repository its account can; it is an environment secret, so only a
  sign job approved on the `signing` branch sees it, and only the two steps named above reference it. Rotate it if the account's access changes.
- A release that is already signed (see above) is skipped by ticks; a manual `-f release=<tag>` signs it again and replaces our zip and checksum.
  If the pirates64 release cannot be read this tick, it is skipped for the tick. A release without an upstream tag `v<version>` or run is left alone, quietly.
